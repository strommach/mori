#ifndef MORI_PIPE_H
#define MORI_PIPE_H

#include "base.h"

#include <stdbool.h>
#include <stddef.h>

/*
 * Run `/bin/sh -c <cmd>` feeding `stdin_data` to child stdin while simultaneously
 * capturing stdout and stderr via a non-blocking poll() loop (deadlock-free for
 * arbitrarily large selections).
 *
 * Returns true if the process was spawned and reaped; child exit code is stored
 * in `*out_exit_code`.
 */
bool mori_pipe_run(const char *cmd, Str8 stdin_data,
                   StrBuf *stdout_out, StrBuf *stderr_out,
                   int *out_exit_code);

#endif /* MORI_PIPE_H */
