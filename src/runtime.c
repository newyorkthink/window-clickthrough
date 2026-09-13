#define _POSIX_C_SOURCE 200809L

#include "window-clickthrough.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

static uint64_t fnv1a64(const char *text)
{
    uint64_t hash = UINT64_C(1469598103934665603);
    const unsigned char *cursor = (const unsigned char *)text;

    while (*cursor != '\0') {
        hash ^= (uint64_t)*cursor++;
        hash *= UINT64_C(1099511628211);
    }

    return hash;
}

static int runtime_directory_is_private(const char *path)
{
    struct stat directory_stat;

    return lstat(path, &directory_stat) == 0 &&
           S_ISDIR(directory_stat.st_mode) &&
           directory_stat.st_uid == getuid() &&
           (directory_stat.st_mode & (S_IRWXG | S_IRWXO)) == 0 &&
           access(path, W_OK | X_OK) == 0;
}

int build_runtime_paths(char *state_path,
                        size_t state_path_size,
                        char *lock_path,
                        size_t lock_path_size,
                        const char *display_name)
{
    const char *runtime_dir = getenv("XDG_RUNTIME_DIR");
    char fallback_dir[PATH_MAX];
    uint64_t display_hash = fnv1a64(display_name != NULL ? display_name : "");

    if (runtime_dir == NULL || runtime_dir[0] != '/' ||
        !runtime_directory_is_private(runtime_dir)) {
        int length = snprintf(fallback_dir,
                              sizeof(fallback_dir),
                              "/tmp/%s-%lu",
                              PROGRAM_NAME,
                              (unsigned long)getuid());
        if (length < 0 || (size_t)length >= sizeof(fallback_dir)) {
            return -1;
        }

        if (mkdir(fallback_dir, 0700) != 0 && errno != EEXIST) {
            perror("mkdir");
            return -1;
        }

        if (!runtime_directory_is_private(fallback_dir)) {
            fprintf(stderr, "%s: unsafe fallback runtime directory\n", PROGRAM_NAME);
            return -1;
        }

        runtime_dir = fallback_dir;
    }

    int state_length = snprintf(state_path,
                                state_path_size,
                                "%s/%s-%016" PRIx64 ".state",
                                runtime_dir,
                                PROGRAM_NAME,
                                display_hash);
    int lock_length = snprintf(lock_path,
                               lock_path_size,
                               "%s/%s-%016" PRIx64 ".lock",
                               runtime_dir,
                               PROGRAM_NAME,
                               display_hash);

    if (state_length < 0 || (size_t)state_length >= state_path_size ||
        lock_length < 0 || (size_t)lock_length >= lock_path_size) {
        fprintf(stderr, "%s: runtime path is too long\n", PROGRAM_NAME);
        return -1;
    }

    return 0;
}

int lock_instance(const char *lock_path)
{
    int descriptor = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (descriptor < 0) {
        perror("open lock file");
        return -1;
    }

    struct stat lock_stat;
    if (fstat(descriptor, &lock_stat) != 0 ||
        !S_ISREG(lock_stat.st_mode) ||
        lock_stat.st_uid != getuid() ||
        (lock_stat.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
        fprintf(stderr, "%s: unsafe lock file\n", PROGRAM_NAME);
        close(descriptor);
        return -1;
    }

    if (flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK) {
            fprintf(stderr, "%s: another instance is already running\n", PROGRAM_NAME);
        } else {
            perror("flock");
        }
        close(descriptor);
        return -1;
    }

    return descriptor;
}

int generate_token(uint32_t token[TOKEN_WORDS])
{
    ssize_t result = getrandom(token, sizeof(uint32_t) * TOKEN_WORDS, 0);
    if (result == (ssize_t)(sizeof(uint32_t) * TOKEN_WORDS)) {
        return 0;
    }

    int descriptor = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (descriptor >= 0) {
        size_t offset = 0;
        unsigned char *buffer = (unsigned char *)token;

        while (offset < sizeof(uint32_t) * TOKEN_WORDS) {
            ssize_t bytes_read = read(descriptor,
                                      buffer + offset,
                                      sizeof(uint32_t) * TOKEN_WORDS - offset);
            if (bytes_read > 0) {
                offset += (size_t)bytes_read;
            } else if (bytes_read < 0 && errno == EINTR) {
                continue;
            } else {
                break;
            }
        }

        close(descriptor);
        if (offset == sizeof(uint32_t) * TOKEN_WORDS) {
            return 0;
        }
    }

    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
        return -1;
    }

    token[0] = (uint32_t)((uint64_t)now.tv_nsec ^ (uint64_t)getpid());
    token[1] = (uint32_t)((uint64_t)now.tv_sec ^ ((uint64_t)getuid() << 16));
    return 0;
}

int write_state_file(const char *state_path, const struct state_collection *state)
{
    char temporary_path[PATH_MAX];
    uint32_t temporary_token[TOKEN_WORDS];
    if (generate_token(temporary_token) != 0) {
        return -1;
    }

    int length = snprintf(temporary_path,
                          sizeof(temporary_path),
                          "%s.tmp.%ld.%08" PRIx32 "%08" PRIx32,
                          state_path,
                          (long)getpid(),
                          temporary_token[0],
                          temporary_token[1]);
    if (length < 0 || (size_t)length >= sizeof(temporary_path)) {
        fprintf(stderr, "%s: temporary state path is too long\n", PROGRAM_NAME);
        return -1;
    }

    int descriptor = open(temporary_path,
                          O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC | O_NOFOLLOW,
                          0600);
    if (descriptor < 0) {
        perror("open state file");
        return -1;
    }

    FILE *stream = fdopen(descriptor, "w");
    if (stream == NULL) {
        close(descriptor);
        unlink(temporary_path);
        return -1;
    }

    int write_failed = fprintf(stream, "version=%d\n", STATE_VERSION) < 0;
    for (size_t index = 0; index < state->count && !write_failed; ++index) {
        const struct state_record *record = &state->records[index];
        write_failed = fprintf(stream,
                               "record=0x%lx 0x%lx %" PRIu32 " %" PRIu32 "\n",
                               (unsigned long)record->client,
                               (unsigned long)record->frame,
                               record->token[0],
                               record->token[1]) < 0;
    }

    if (write_failed || fflush(stream) != 0 || fsync(descriptor) != 0) {
        perror("fsync state file");
        fclose(stream);
        unlink(temporary_path);
        return -1;
    }

    if (fclose(stream) != 0) {
        perror("close state file");
        unlink(temporary_path);
        return -1;
    }

    if (rename(temporary_path, state_path) != 0) {
        perror("rename state file");
        unlink(temporary_path);
        return -1;
    }

    return 0;
}

static int parse_unsigned_long(const char *text, unsigned long *value)
{
    char *end = NULL;
    errno = 0;
    unsigned long parsed = strtoul(text, &end, 0);

    if (errno != 0 || end == text || *end != '\0') {
        return -1;
    }

    *value = parsed;
    return 0;
}

int read_state_file(const char *state_path, struct state_collection *state)
{
    memset(state, 0, sizeof(*state));
    int descriptor = open(state_path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0) {
        return errno == ENOENT ? 0 : -1;
    }

    struct stat state_stat;
    if (fstat(descriptor, &state_stat) != 0 ||
        !S_ISREG(state_stat.st_mode) ||
        state_stat.st_uid != getuid() ||
        (state_stat.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
        close(descriptor);
        return -1;
    }

    FILE *stream = fdopen(descriptor, "r");
    if (stream == NULL) {
        close(descriptor);
        return -1;
    }

    char line[128];
    int version = 0;
    unsigned legacy_fields = 0;
    struct state_record legacy_record = {0};

    while (fgets(line, sizeof(line), stream) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        char *separator = strchr(line, '=');
        if (separator == NULL) {
            continue;
        }

        *separator = '\0';
        const char *key = line;
        const char *value = separator + 1;
        unsigned long parsed = 0;

        if (strcmp(key, "version") == 0 && parse_unsigned_long(value, &parsed) == 0) {
            version = (int)parsed;
            legacy_fields |= 1U << 0;
        } else if (strcmp(key, "client") == 0 && parse_unsigned_long(value, &parsed) == 0) {
            legacy_record.client = (Window)parsed;
            legacy_fields |= 1U << 1;
        } else if (strcmp(key, "frame") == 0 && parse_unsigned_long(value, &parsed) == 0) {
            legacy_record.frame = (Window)parsed;
            legacy_fields |= 1U << 2;
        } else if (strcmp(key, "token0") == 0 && parse_unsigned_long(value, &parsed) == 0 &&
                   parsed <= UINT32_MAX) {
            legacy_record.token[0] = (uint32_t)parsed;
            legacy_fields |= 1U << 3;
        } else if (strcmp(key, "token1") == 0 && parse_unsigned_long(value, &parsed) == 0 &&
                   parsed <= UINT32_MAX) {
            legacy_record.token[1] = (uint32_t)parsed;
            legacy_fields |= 1U << 4;
        } else if (strcmp(key, "record") == 0) {
            unsigned long client = 0;
            unsigned long frame = 0;
            uint32_t token0 = 0;
            uint32_t token1 = 0;
            char trailing = '\0';
            if (state->count >= MAX_STATE_RECORDS ||
                sscanf(value,
                       "%lx %lx %" SCNu32 " %" SCNu32 " %c",
                       &client,
                       &frame,
                       &token0,
                       &token1,
                       &trailing) != 4 ||
                client == 0) {
                fclose(stream);
                return -1;
            }
            state->records[state->count++] = (struct state_record){
                .client = (Window)client,
                .frame = (Window)frame,
                .token = {token0, token1},
            };
        }
    }

    int read_error = ferror(stream);
    int close_result = fclose(stream);

    if (read_error || close_result != 0) {
        return -1;
    }

    if (version == 1 && legacy_fields == 0x1fU && legacy_record.client != None) {
        state->count = 1;
        state->records[0] = legacy_record;
        return 1;
    }

    if (version != STATE_VERSION || legacy_fields != 1U || state->count == 0) {
        return -1;
    }

    return 1;
}
