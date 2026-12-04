#ifndef FSOS_LINUX_CONSOLE_H
#define FSOS_LINUX_CONSOLE_H

#define LINUX_CONSOLE_COMMAND_MAX 200
#define LINUX_CONSOLE_READ_MAX 4096

/* owner is the FSOS terminal PID; 0 is the kernel recovery console. */
int linux_console_command(int owner, const char* command);
int linux_console_poll(int owner, char* output, int capacity);
int linux_console_status(int owner); /* 1=running, 0=finished, negative=error */
void linux_console_close(int owner);
void linux_console_cancel(int owner);
int linux_console_write(int owner, const char* bytes, int length);
int linux_console_read_input(int owner, char* bytes, int capacity);
int linux_console_input(int owner, const char* bytes, int length);
int linux_console_eof(int owner);
int linux_console_poll_events(int owner, int events);
void linux_console_exit(int owner, int pid, const char* cwd, int status);

#endif
