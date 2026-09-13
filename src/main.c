#define _POSIX_C_SOURCE 200809L

#include "window-clickthrough.h"

#include <X11/extensions/shape.h>

#include <errno.h>
#include <string.h>
#include <unistd.h>

static void print_usage(FILE *stream)
{
    fprintf(stream,
            "Usage: %s [--restore|--status|--help|--version]\n"
            "\n"
            "Without arguments:\n"
            "  Select a window and toggle its mouse click-through state.\n"
            "  Multiple windows can be active at the same time.\n"
            "\n"
            "Options:\n"
            "  --restore  Restore all active windows.\n"
            "  --status   Print all active windows.\n"
            "  --help     Show this help.\n"
            "  --version  Show the program version.\n",
            PROGRAM_NAME);
}

static int record_is_active(const struct state_record *record, Atom token_atom)
{
    return window_has_token(record->client, token_atom, record->token) ||
           window_has_token(record->frame, token_atom, record->token);
}

static int restore_record(const struct state_record *record, Atom token_atom)
{
    int client_matches = window_has_token(record->client, token_atom, record->token);
    int frame_matches = window_has_token(record->frame, token_atom, record->token);

    if (client_matches && restore_default_input_shape(record->client) != 0) {
        return -1;
    }
    if (frame_matches && restore_default_input_shape(record->frame) != 0) {
        return -1;
    }

    if (client_matches) {
        delete_token_property(record->client, token_atom);
    }
    if (frame_matches) {
        delete_token_property(record->frame, token_atom);
    }

    return client_matches || frame_matches;
}

static int save_collection(const char *state_path, const struct state_collection *state)
{
    if (state->count > 0) {
        return write_state_file(state_path, state);
    }

    if (unlink(state_path) != 0 && errno != ENOENT) {
        perror("unlink state file");
        return -1;
    }
    return 0;
}

static void remove_record(struct state_collection *state, size_t index)
{
    if (index + 1 < state->count) {
        memmove(&state->records[index],
                &state->records[index + 1],
                (state->count - index - 1) * sizeof(state->records[0]));
    }
    --state->count;
}

static int remove_stale_records(struct state_collection *state, Atom token_atom)
{
    int changed = 0;
    size_t index = 0;

    while (index < state->count) {
        if (record_is_active(&state->records[index], token_atom)) {
            ++index;
        } else {
            remove_record(state, index);
            changed = 1;
        }
    }
    return changed;
}

static size_t find_record(const struct state_collection *state,
                          Window client,
                          Window frame,
                          Atom token_atom)
{
    for (size_t index = 0; index < state->count; ++index) {
        const struct state_record *record = &state->records[index];
        if ((record->client == client ||
             (frame != None && record->frame == frame)) &&
            record_is_active(record, token_atom)) {
            return index;
        }
    }
    return state->count;
}

static int temporarily_restore_all(const struct state_collection *state, Atom token_atom)
{
    for (size_t index = 0; index < state->count; ++index) {
        const struct state_record *record = &state->records[index];
        if ((window_has_token(record->client, token_atom, record->token) &&
             restore_default_input_shape(record->client) != 0) ||
            (window_has_token(record->frame, token_atom, record->token) &&
             restore_default_input_shape(record->frame) != 0)) {
            return -1;
        }
    }
    return 0;
}

static int reapply_all(const struct state_collection *state, Atom token_atom)
{
    for (size_t index = 0; index < state->count; ++index) {
        const struct state_record *record = &state->records[index];
        if ((window_has_token(record->client, token_atom, record->token) &&
             set_empty_input_shape(record->client) != 0) ||
            (window_has_token(record->frame, token_atom, record->token) &&
             set_empty_input_shape(record->frame) != 0)) {
            return -1;
        }
    }
    return 0;
}

static int disable_selected(const char *state_path,
                            struct state_collection *state,
                            size_t index,
                            Atom token_atom)
{
    Window client = state->records[index].client;
    if (restore_record(&state->records[index], token_atom) < 0) {
        fprintf(stderr, "%s: could not restore mouse input\n", PROGRAM_NAME);
        return -1;
    }

    remove_record(state, index);
    if (save_collection(state_path, state) != 0) {
        return -1;
    }

    printf("Mouse click-through disabled for window 0x%lx\n", (unsigned long)client);
    return 0;
}

static int enable_selected(const char *state_path,
                           struct state_collection *state,
                           Window client,
                           Window frame,
                           Atom token_atom)
{
    if (state->count >= MAX_STATE_RECORDS) {
        fprintf(stderr, "%s: too many active windows\n", PROGRAM_NAME);
        return -1;
    }

    struct state_record record = {
        .client = client,
        .frame = frame,
        .token = {0, 0},
    };

    if (generate_token(record.token) != 0) {
        fprintf(stderr, "%s: could not generate a state token\n", PROGRAM_NAME);
        return -1;
    }

    if (set_token_property(client, token_atom, record.token) != 0 ||
        (frame != None && set_token_property(frame, token_atom, record.token) != 0)) {
        delete_token_property(client, token_atom);
        delete_token_property(frame, token_atom);
        fprintf(stderr, "%s: could not mark the selected window\n", PROGRAM_NAME);
        return -1;
    }

    if (set_empty_input_shape(client) != 0 ||
        (frame != None && set_empty_input_shape(frame) != 0)) {
        restore_default_input_shape(client);
        restore_default_input_shape(frame);
        delete_token_property(client, token_atom);
        delete_token_property(frame, token_atom);
        fprintf(stderr, "%s: could not enable mouse click-through\n", PROGRAM_NAME);
        return -1;
    }

    state->records[state->count++] = record;
    if (write_state_file(state_path, state) != 0) {
        --state->count;
        restore_default_input_shape(client);
        restore_default_input_shape(frame);
        delete_token_property(client, token_atom);
        delete_token_property(frame, token_atom);
        return -1;
    }

    printf("Mouse click-through enabled for window 0x%lx\n", (unsigned long)client);
    return 0;
}

static int toggle_selected(const char *state_path,
                           struct state_collection *state,
                           Window root,
                           Atom token_atom)
{
    if (temporarily_restore_all(state, token_atom) != 0) {
        fprintf(stderr, "%s: could not prepare active windows for selection\n", PROGRAM_NAME);
        return -1;
    }

    Window client = select_window(root);
    if (client == None) {
        return reapply_all(state, token_atom);
    }

    Window frame = get_frame_window(client, root);
    size_t index = find_record(state, client, frame, token_atom);
    if (index < state->count) {
        int result = disable_selected(state_path, state, index, token_atom);
        if (reapply_all(state, token_atom) != 0) {
            return -1;
        }
        return result;
    }
    if (reapply_all(state, token_atom) != 0) {
        return -1;
    }
    return enable_selected(state_path, state, client, frame, token_atom);
}

static int restore_all(const char *state_path,
                       struct state_collection *state,
                       Atom token_atom)
{
    size_t restored = 0;
    for (size_t index = 0; index < state->count; ++index) {
        int result = restore_record(&state->records[index], token_atom);
        if (result < 0) {
            fprintf(stderr, "%s: could not restore all windows\n", PROGRAM_NAME);
            return -1;
        }
        restored += result > 0;
    }

    state->count = 0;
    if (save_collection(state_path, state) != 0) {
        return -1;
    }

    if (restored > 0) {
        printf("Mouse click-through disabled for %zu window%s\n",
               restored,
               restored == 1 ? "" : "s");
    } else {
        printf("No active window\n");
    }
    return 0;
}

int main(int argc, char **argv)
{
    enum action {
        ACTION_TOGGLE,
        ACTION_RESTORE,
        ACTION_STATUS,
    } requested_action = ACTION_TOGGLE;

    if (argc == 2) {
        if (strcmp(argv[1], "--restore") == 0) {
            requested_action = ACTION_RESTORE;
        } else if (strcmp(argv[1], "--status") == 0) {
            requested_action = ACTION_STATUS;
        } else if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
            print_usage(stdout);
            return 0;
        } else if (strcmp(argv[1], "--version") == 0) {
            printf("%s %s\n", PROGRAM_NAME, PROGRAM_VERSION);
            return 0;
        } else {
            print_usage(stderr);
            return 2;
        }
    } else if (argc > 2) {
        print_usage(stderr);
        return 2;
    }

    g_display = XOpenDisplay(NULL);
    if (g_display == NULL) {
        fprintf(stderr, "%s: could not connect to the X11 display\n", PROGRAM_NAME);
        return 1;
    }

    XSetErrorHandler(x_error_handler);

    int shape_event_base = 0;
    int shape_error_base = 0;
    int shape_major = 0;
    int shape_minor = 0;

    if (!XShapeQueryExtension(g_display, &shape_event_base, &shape_error_base) ||
        !XShapeQueryVersion(g_display, &shape_major, &shape_minor) ||
        shape_major < 1 || (shape_major == 1 && shape_minor < 1)) {
        fprintf(stderr,
                "%s: the X11 SHAPE extension with input regions is unavailable\n",
                PROGRAM_NAME);
        XCloseDisplay(g_display);
        return 1;
    }

    char state_path[PATH_MAX];
    char lock_path[PATH_MAX];
    if (build_runtime_paths(state_path,
                            sizeof(state_path),
                            lock_path,
                            sizeof(lock_path),
                            DisplayString(g_display)) != 0) {
        XCloseDisplay(g_display);
        return 1;
    }

    int lock_descriptor = lock_instance(lock_path);
    if (lock_descriptor < 0) {
        XCloseDisplay(g_display);
        return 1;
    }

    Atom token_atom = XInternAtom(g_display, "_WINDOW_CLICKTHROUGH_TOKEN", False);
    Window root = DefaultRootWindow(g_display);
    struct state_collection state;
    int state_result = read_state_file(state_path, &state);

    if (state_result < 0) {
        fprintf(stderr, "%s: invalid state file removed\n", PROGRAM_NAME);
        if (unlink(state_path) != 0 && errno != ENOENT) {
            perror("unlink state file");
            close(lock_descriptor);
            XCloseDisplay(g_display);
            return 1;
        }
        memset(&state, 0, sizeof(state));
    }

    int stale_removed = remove_stale_records(&state, token_atom);
    int exit_status = 0;

    if (requested_action == ACTION_STATUS) {
        if (stale_removed && save_collection(state_path, &state) != 0) {
            exit_status = 1;
        } else if (state.count > 0) {
            printf("active %zu\n", state.count);
            for (size_t index = 0; index < state.count; ++index) {
                printf("window 0x%lx\n", (unsigned long)state.records[index].client);
            }
        } else {
            printf("inactive\n");
            exit_status = 1;
        }
    } else if (requested_action == ACTION_RESTORE) {
        exit_status = restore_all(state_path, &state, token_atom) == 0 ? 0 : 1;
    } else if (stale_removed && save_collection(state_path, &state) != 0) {
        exit_status = 1;
    } else {
        exit_status = toggle_selected(state_path, &state, root, token_atom) == 0 ? 0 : 1;
    }

    close(lock_descriptor);
    XCloseDisplay(g_display);
    return exit_status;
}
