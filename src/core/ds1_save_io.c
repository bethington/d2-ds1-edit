#include <errno.h>
#include <limits.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>
#define save_pid _getpid
#else
#include <unistd.h>
#define save_pid getpid
#endif
#include "structs.h"
#include "core/ds1.h"
#include "core/ds1_save_io.h"
#include "core/project.h"
#include "error.h"

static const DS1_SAVE_IO default_io = {fopen, fwrite, fputc, fclose, rename, remove};
static unsigned stage_serial;
const char ds1_save_legacy_tags_error[] =
    "Saving version 2/3 DS1 maps is disabled because their tag-layer conversion "
    "is unverified. Your files have not been changed.";

static int fail(char *error, size_t cap, const char *operation, const char *path)
{
    if (error && cap) snprintf(error, cap, "%s: %s (errno=%d)", operation, path, errno);
    return 0;
}

int ds1_save_with_io(int index, int temporary, const DS1_SAVE_IO *io,
                     char *error, size_t cap)
{
    char destination[256], stem[256], backup[512] = "", stage[512];
    FILE *out = NULL;
    size_t length;
    int redirected = 0, attempt, had_destination, closed, serialized;
    unsigned slot;
    if (error && cap) error[0] = 0;
    if (!io || !io->open || !io->write || !io->write_byte || !io->close ||
        !io->rename || !io->remove || !glb_ds1 || index < 0 || index >= DS1_MAX)
        return fail(error, cap, "Invalid save request", "map or I/O operations");
    /* The v18 writer omits the implicit tag layer of v2/v3. Reject before
     * project directory creation, staging, backups, or editor state changes. */
    if (glb_ds1[index].version == 2 || glb_ds1[index].version == 3)
    {
        if (error && cap) snprintf(error, cap, "%s", ds1_save_legacy_tags_error);
        return 0;
    }
    if (!memchr(glb_ds1[index].name, 0, sizeof glb_ds1[index].name))
        return fail(error, cap, "Invalid save path", "unterminated map name");
    length = strlen(glb_ds1[index].name);
    if (length < 4 || length >= sizeof destination)
        return fail(error, cap, "Invalid save path", glb_ds1[index].name);
    strcpy(destination, glb_ds1[index].name);
    if (!temporary)
    {
        redirected = project_redirect_ds1_save_path(glb_ds1[index].name,
                                                     destination, sizeof destination);
        if (redirected < 0)
            return fail(error, cap, "Cannot resolve save path", glb_ds1[index].name);
        if (redirected && !project_ensure_parent_dirs(destination))
            return fail(error, cap, "Cannot create save directories", destination);
    }
    length = strlen(destination);
    if (length < 4) return fail(error, cap, "Invalid destination", destination);
    memcpy(stem, destination, length - 4); stem[length - 4] = 0;
    if (temporary) snprintf(destination, sizeof destination, "%s.tmp", stem);

    /* C11 exclusive create: never truncate an unrelated staging file. Each
     * attempt is a sibling, so publication stays on the same filesystem. */
    for (attempt = 0; attempt < 100; ++attempt)
    {
        snprintf(stage, sizeof stage, "%s.stage-%lu-%u", destination,
                 (unsigned long)save_pid(), stage_serial++);
        out = io->open(stage, "wbx");
        if (out || errno != EEXIST) break;
    }
    if (!out) return fail(error, cap, "Cannot create staged map", stage);
    serialized = ds1_write_stream(index, out, io, error, cap);
    closed = io->close(out); /* always release owned handle */
    if (!serialized || closed != 0)
    {
        if (serialized) fail(error, cap, "Cannot close staged map", stage);
        io->remove(stage);
        return 0;
    }
    had_destination = a5_file_exists(destination);
    if (had_destination)
    {
        if (temporary)
        {
            /* A rolling autosave needs rollback too. Its private old-file name
             * is retained on failure, removed only after successful replacement. */
            snprintf(backup, sizeof backup, "%s.previous", stage);
            if (a5_file_exists(backup))
            { io->remove(stage); return fail(error, cap, "Autosave recovery path exists", backup); }
        }
        else
        {
            for (slot = 0; ; ++slot)
            {
                snprintf(backup, sizeof backup, "%s-%03u.ds1", stem, slot);
                if (!a5_file_exists(backup)) break;
                if (slot == UINT_MAX)
                { io->remove(stage); return fail(error, cap, "No backup slot available", stem); }
            }
        }
        if (io->rename(destination, backup) != 0)
        { io->remove(stage); return fail(error, cap, "Cannot back up map", destination); }
    }
    if (io->rename(stage, destination) != 0)
    {
        int publish_errno = errno;
        if (had_destination && io->rename(backup, destination) != 0)
        {
            if (error && cap) snprintf(error, cap,
                "Cannot publish %s; rollback failed. Original map is recoverable at %s",
                destination, backup);
        }
        else { errno = publish_errno; fail(error, cap, "Cannot publish map", destination); }
        io->remove(stage);
        return 0;
    }
    if (temporary && had_destination) io->remove(backup);
    if (redirected) strcpy(glb_ds1[index].name, destination);
    if (glb_config.workspace_enable) ++glb_ds1[index].save_count;
    return 1;
}

int ds1_save_checked(int index, int temporary, char *error, size_t cap)
{ return ds1_save_with_io(index, temporary, &default_io, error, cap); }

void ds1_save(int index, int temporary)
{
    char error[1024];
    if (index >= 0 && index < DS1_MAX && glb_ds1 && !glb_ds1[index].name[0]) return;
    if (!ds1_save_checked(index, temporary, error, sizeof error)) ds1edit_error(error);
}
