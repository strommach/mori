#ifndef MORI_IPC_H
#define MORI_IPC_H

#include "base.h"
#include "editor.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct MoriIpc MoriIpc;

/* Open listening Unix domain socket. If `path` is NULL, creates /tmp/mori-<uid>/mori-<pid>.sock. */
MoriIpc *ipc_open(const char *path);
void ipc_close(MoriIpc *ipc);
const char *ipc_socket_path(const MoriIpc *ipc);

/* Collect listening + connected client fds for multiplexing in poll(). Returns count written. */
size_t ipc_get_fds(const MoriIpc *ipc, int *out_fds, size_t max_fds);

/* Non-blocking accept/read/dispatch against `ed`. Returns true if `ed` state was mutated. */
bool ipc_service(MoriIpc *ipc, MoriEditor *ed);

/* Broadcast a live event line to all SUBSCRIBE clients (`EVENT <kind> <buf_id> <detail>\n`). */
void ipc_emit_event(MoriIpc *ipc, const char *kind, uint32_t buf_id, const char *detail);

/* Callback adapter suitable for MoriEditor.event_hook. */
void ipc_editor_hook(void *ctx, const char *kind, uint32_t buf_id, const char *detail);

#endif /* MORI_IPC_H */
