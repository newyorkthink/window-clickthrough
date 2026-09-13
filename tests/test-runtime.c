#define _POSIX_C_SOURCE 200809L

#include "../src/window-clickthrough.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int records_match(const struct state_record *left,
                         const struct state_record *right)
{
    return left->client == right->client &&
           left->frame == right->frame &&
           left->token[0] == right->token[0] &&
           left->token[1] == right->token[1];
}

int main(void)
{
    char directory_template[] = "/tmp/window-clickthrough-test-XXXXXX";
    char *directory = mkdtemp(directory_template);
    if (directory == NULL) {
        perror("mkdtemp");
        return 1;
    }

    char state_path[PATH_MAX];
    char target_path[PATH_MAX];
    int state_length = snprintf(state_path, sizeof(state_path), "%s/state", directory);
    int target_length = snprintf(target_path, sizeof(target_path), "%s/target", directory);
    if (state_length < 0 || (size_t)state_length >= sizeof(state_path) ||
        target_length < 0 || (size_t)target_length >= sizeof(target_path)) {
        rmdir(directory);
        return 1;
    }

    const struct state_collection expected = {
        .count = 2,
        .records = {
            {
                .client = (Window)0x1234,
                .frame = (Window)0x5678,
                .token = {UINT32_C(0x11223344), UINT32_C(0x55667788)},
            },
            {
                .client = (Window)0x9abc,
                .frame = None,
                .token = {UINT32_C(0x99aabbcc), UINT32_C(0xddeeff00)},
            },
        },
    };
    struct state_collection actual;

    if (write_state_file(state_path, &expected) != 0 ||
        read_state_file(state_path, &actual) != 1 ||
        actual.count != expected.count ||
        !records_match(&expected.records[0], &actual.records[0]) ||
        !records_match(&expected.records[1], &actual.records[1])) {
        unlink(state_path);
        rmdir(directory);
        return 1;
    }

    if (chmod(state_path, 0644) != 0 || read_state_file(state_path, &actual) != -1) {
        unlink(state_path);
        rmdir(directory);
        return 1;
    }

    if (rename(state_path, target_path) != 0 ||
        chmod(target_path, 0600) != 0 ||
        symlink(target_path, state_path) != 0 ||
        read_state_file(state_path, &actual) != -1) {
        unlink(state_path);
        unlink(target_path);
        rmdir(directory);
        return 1;
    }

    if (unlink(state_path) != 0 || unlink(target_path) != 0) {
        rmdir(directory);
        return 1;
    }

    int descriptor = open(state_path, O_CREAT | O_WRONLY | O_TRUNC, 0600);
    const char legacy_state[] =
        "version=1\n"
        "client=0x1234\n"
        "frame=0x5678\n"
        "token0=287454020\n"
        "token1=1432778632\n";
    if (descriptor < 0 ||
        write(descriptor, legacy_state, sizeof(legacy_state) - 1) !=
            (ssize_t)(sizeof(legacy_state) - 1) ||
        close(descriptor) != 0 ||
        read_state_file(state_path, &actual) != 1 ||
        actual.count != 1 ||
        !records_match(&expected.records[0], &actual.records[0])) {
        if (descriptor >= 0) {
            close(descriptor);
        }
        unlink(state_path);
        rmdir(directory);
        return 1;
    }

    if (unlink(state_path) != 0 || rmdir(directory) != 0) {
        return 1;
    }

    return 0;
}
