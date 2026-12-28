#include <stdio.h>
#include <string.h>
#include <undoscrt/stdio.h>
#include <userspace.h>

namespace {
char *skip_space(char *text) {
  while (*text == ' ' || *text == '\t') ++text;
  return text;
}

int run(char *command) {
  char *path = skip_space(command);
  char *arguments = path;
  while (*arguments && *arguments != ' ' && *arguments != '\t') ++arguments;
  if (*arguments) *arguments++ = '\0';
  if (!*path) return 0;

  HANDLE input = 0;
  HANDLE output = 0;
  HANDLE error = 0;
  if (crt_get_std_handle(StdHandleSelector_Stdin, &input) ||
      crt_get_std_handle(StdHandleSelector_Stdout, &output) ||
      crt_get_std_handle(StdHandleSelector_Stderr, &error)) {
    puts("sh: standard streams are unavailable");
    return 1;
  }
  const uint32_t handles[] = {
      static_cast<uint32_t>(input),
      static_cast<uint32_t>(output),
      static_cast<uint32_t>(error),
  };
  HANDLE child = 0;
  const auto created = UD_SYS_CreateProcessV1(
      path, arguments, ProcessFlags_None, handles, 3, &child);
  if (created != SyscallReturnCode_OKAY) {
    puts("sh: command not found");
    return 1;
  }
  uint32_t status = 0;
  const auto waited = UD_SYS_WaitProcessV1(child, WaitTimeout_Infinite, &status);
  (void) UD_SYS_CloseV1(child);
  if (waited != SyscallReturnCode_OKAY) {
    puts("sh: failed to wait for command");
    return 1;
  }
  return status == 0 ? 0 : 1;
}
} // namespace

extern "C" int main(int, char **) {
  char line[256];
  for (;;) {
    fputs("sh> ", stdout);
    fflush(stdout);
    if (!fgets(line, sizeof(line), stdin)) return 0;
    char *end = line;
    while (*end && *end != '\r' && *end != '\n') ++end;
    *end = '\0';
    char *command = skip_space(line);
    if (!*command) continue;
    if (!strcmp(command, "exit")) return 0;
    if (!strcmp(command, "help")) {
      puts("Builtins: help, clear, exit, echo TEXT, run PATH [ARGS]");
      continue;
    }
    if (!strcmp(command, "clear")) {
      fputs("\033[2J\033[H", stdout);
      continue;
    }
    if (!strncmp(command, "echo ", 5)) {
      puts(command + 5);
      continue;
    }
    if (!strcmp(command, "echo")) {
      putchar('\n');
      continue;
    }
    if (!strncmp(command, "run ", 4)) {
      (void) run(command + 4);
      continue;
    }
    puts("sh: unknown command");
  }
}
