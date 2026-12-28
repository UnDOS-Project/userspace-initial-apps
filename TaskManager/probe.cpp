#include <userspace.h>
#include <undoscrt/stdio.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model.hpp"

namespace {

struct Snapshot {
  TaskSnapshotHeaderV1 header{};
  TaskCpuRecordV1 *cpus{nullptr};
  TaskProcessRecordV1 *processes{nullptr};
  uint8_t *names{nullptr};
  uint32_t cpuCapacity{0};
  uint32_t processCapacity{0};
  uint32_t nameCapacity{0};
  uint32_t cpuCount{0};
  uint32_t processCount{0};
  uint32_t nameBytes{0};
};

bool initialize(Snapshot &snapshot) noexcept {
  uint32_t cpuLength = 0, processLength = 0, nameLength = 0;
  uint32_t requiredCpus = 0, requiredProcesses = 0, requiredNames = 0;
  uint32_t writtenCpus = 0, writtenProcesses = 0, writtenNames = 0;
  TaskSnapshotHeaderV1 header{};
  if (UD_SYS_GetTaskSnapshotV1(
          1, nullptr, &cpuLength, nullptr, &processLength, nullptr,
          &nameLength, &header, &requiredCpus, &requiredProcesses,
          &requiredNames, &writtenCpus, &writtenProcesses, &writtenNames) !=
      SyscallReturnCode_OKAY)
    return false;
  snapshot.cpus = requiredCpus
      ? static_cast<TaskCpuRecordV1 *>(
            malloc(static_cast<size_t>(requiredCpus) * sizeof(TaskCpuRecordV1)))
      : nullptr;
  snapshot.processes = requiredProcesses
      ? static_cast<TaskProcessRecordV1 *>(
            malloc(static_cast<size_t>(requiredProcesses) *
                   sizeof(TaskProcessRecordV1)))
      : nullptr;
  snapshot.names = requiredNames
      ? static_cast<uint8_t *>(malloc(requiredNames))
      : nullptr;
  if ((requiredCpus && !snapshot.cpus) ||
      (requiredProcesses && !snapshot.processes) ||
      (requiredNames && !snapshot.names))
    return false;
  snapshot.cpuCapacity = requiredCpus;
  snapshot.processCapacity = requiredProcesses;
  snapshot.nameCapacity = requiredNames;
  return true;
}

bool capture(Snapshot &snapshot) noexcept {
  uint32_t cpuCapacity = snapshot.cpuCapacity;
  uint32_t processCapacity = snapshot.processCapacity;
  uint32_t nameCapacity = snapshot.nameCapacity;
  uint32_t requiredCpus = 0, requiredProcesses = 0, requiredNames = 0;
  uint32_t writtenCpus = 0, writtenProcesses = 0, writtenNames = 0;
  TaskSnapshotHeaderV1 header{};
  const uint32_t status = UD_SYS_GetTaskSnapshotV1(
      0, snapshot.cpus, &cpuCapacity, snapshot.processes, &processCapacity,
      snapshot.names, &nameCapacity, &header, &requiredCpus,
      &requiredProcesses, &requiredNames, &writtenCpus, &writtenProcesses,
      &writtenNames);
  if (status != SyscallReturnCode_OKAY ||
      requiredCpus > snapshot.cpuCapacity ||
      requiredProcesses > snapshot.processCapacity ||
      requiredNames > snapshot.nameCapacity ||
      writtenCpus != requiredCpus ||
      writtenProcesses != requiredProcesses ||
      writtenNames != requiredNames ||
      !taskmgr::validate_snapshot(
          header, snapshot.cpus, writtenCpus, snapshot.processes,
          writtenProcesses, snapshot.names, writtenNames))
    return false;
  snapshot.header = header;
  snapshot.cpuCount = writtenCpus;
  snapshot.processCount = writtenProcesses;
  snapshot.nameBytes = writtenNames;
  return true;
}

int find_self(const Snapshot &snapshot) noexcept {
  constexpr char Prefix[] = "taskprob.elf#";
  for (uint32_t i = 0; i < snapshot.processCount; ++i) {
    const auto &process = snapshot.processes[i];
    if (process.nameBytes <= sizeof(Prefix) - 1 ||
        process.nameOffset > snapshot.nameBytes ||
        process.nameBytes > snapshot.nameBytes - process.nameOffset)
      continue;
    const auto *name = snapshot.names + process.nameOffset;
    size_t j = 0;
    while (j < sizeof(Prefix) - 1 && name[j] == Prefix[j]) ++j;
    if (j == sizeof(Prefix) - 1) return static_cast<int>(i);
  }
  return -1;
}

void append_u64(char *out, size_t capacity, size_t &length,
                uint64_t value) noexcept {
  char reverse[24];
  size_t digits = 0;
  do {
    reverse[digits++] = static_cast<char>('0' + value % 10);
    value /= 10;
  } while (value && digits < sizeof(reverse));
  while (digits && length + 1 < capacity)
    out[length++] = reverse[--digits];
  out[length] = 0;
}

void report(const char *prefix, uint64_t value) noexcept {
  char message[96]{};
  size_t length = 0;
  while (prefix[length] && length + 1 < sizeof(message)) {
    message[length] = prefix[length];
    ++length;
  }
  append_u64(message, sizeof(message), length, value);
  printf("%s\n", message);
}

constexpr uint32_t kLogSnapshotMaximum = 73472;

bool read_kernel_log(uint8_t *data, uint32_t &length) noexcept {
  length = 0;
  uint32_t expected = 0;
  for (uint32_t calls = 0; calls <= kLogSnapshotMaximum / 256; ++calls) {
    const uint32_t remaining = kLogSnapshotMaximum - length;
    uint32_t transferred = remaining < 256 ? remaining : 256;
    uint32_t required = 0;
    if (UD_SYS_GetKernelLogSnapshotV1(length, data + length, &transferred,
                                     &required) !=
            SyscallReturnCode_OKAY ||
        required > kLogSnapshotMaximum || transferred > 256 ||
        transferred > kLogSnapshotMaximum - length)
      return false;
    if (calls == 0) expected = required;
    else if (required != expected) return false;
    length += transferred;
    if (length == expected) return true;
    if (!transferred || length > expected) return false;
  }
  return false;
}

bool probe_repeat_snapshot() noexcept {
  constexpr uint32_t maximum = kLogSnapshotMaximum;
  auto *first = static_cast<uint8_t *>(malloc(maximum));
  auto *second = static_cast<uint8_t *>(malloc(maximum));
  if (!first || !second) {
    free(first);
    free(second);
    return false;
  }
  bool matched = false;
  for (uint32_t attempt = 0; attempt < 8 && !matched; ++attempt) {
    uint32_t firstLength = 0, secondLength = 0;
    matched = read_kernel_log(first, firstLength) &&
              read_kernel_log(second, secondLength) &&
              firstLength > 0 &&
              firstLength == secondLength &&
              memcmp(first, second, firstLength) == 0;
  }
  free(first);
  free(second);
  return matched;
}

bool probe_kernel_log_snapshot() noexcept {
  uint32_t dataLength = 0;
  uint32_t requiredBytes = 0;
  if (UD_SYS_GetKernelLogSnapshotV1(0, nullptr, &dataLength,
                                    &requiredBytes) !=
          SyscallReturnCode_OKAY ||
      dataLength != 0) {
    printf("KernelLogProbe: FAIL snapshot query\n");
    return false;
  }

  uint32_t invalidLength = 1;
  uint32_t invalidRequired = 0;
  if (UD_SYS_GetKernelLogSnapshotV1(0, nullptr, &invalidLength,
                                    &invalidRequired) !=
          SyscallReturnCode_INVALID_ARGUMENT ||
      invalidLength != 0 || invalidRequired != 0) {
    printf("KernelLogProbe: FAIL null/nonzero validation\n");
    return false;
  }

  uint8_t *invalidData = reinterpret_cast<uint8_t *>(1);
  uint32_t invalidDataLength = 4096;
  uint32_t invalidDataRequired = 0;
  if (UD_SYS_GetKernelLogSnapshotV1(
          0, invalidData, &invalidDataLength, &invalidDataRequired) !=
      SyscallReturnCode_INVALID_ADDRESS) {
    printf("KernelLogProbe: FAIL invalid data mapping\n");
    return false;
  }

  auto *data = static_cast<uint8_t *>(malloc(kLogSnapshotMaximum));
  if (!data) {
    printf("KernelLogProbe: FAIL allocation\n");
    return false;
  }

  if (requiredBytes) {
    uint32_t partialLength = 1;
    uint32_t partialRequired = 0;
    if (UD_SYS_GetKernelLogSnapshotV1(0, data, &partialLength,
                                      &partialRequired) != SyscallReturnCode_OKAY ||
        partialLength != 1 || partialRequired < partialLength) {
      free(data);
      printf("KernelLogProbe: FAIL partial read\n");
      return false;
    }
  }

  bool valid = false;
  for (uint32_t attempt = 0; attempt < 3 && !valid; ++attempt) {
    valid = read_kernel_log(data, dataLength);
  }
  free(data);
  if (!valid) {
    printf("KernelLogProbe: FAIL snapshot fill\n");
    return false;
  }
  if (!probe_repeat_snapshot()) {
    printf("KernelLogProbe: FAIL repeated non-clearing snapshot\n");
    return false;
  }
  printf("KernelLogProbe: PASS bytes=%u\n", dataLength);
  return true;
}

bool capture_group(uint32_t count, const char *arguments) noexcept {
  struct Child {
    HANDLE source{0}, sink{0}, process{0};
    bool done{false};
    bool ready{false};
    uint32_t readyMatch{0};
  } children[2]{};
  bool failed = false;
  for (uint32_t i = 0; i < count; ++i) {
    auto &child = children[i];
    if (UD_SYS_CreateV1(&child.source, &child.sink) != SyscallReturnCode_OKAY) {
      failed = true;
      break;
    }
    HANDLE reader = 0;
    if (UD_SYS_CreateReaderV1(child.sink, &reader) != SyscallReturnCode_OKAY) {
      failed = true;
      break;
    }
    const uint32_t launchHandles[] = {static_cast<uint32_t>(reader),
                                      static_cast<uint32_t>(child.sink),
                                      static_cast<uint32_t>(child.sink)};
    const auto created = UD_SYS_CreateProcessV1("/System/taskprob.elf", arguments,
                                                ProcessFlags_None, launchHandles, 3,
                                                &child.process);
    const auto closed = UD_SYS_CloseV1(reader);
    if (created != SyscallReturnCode_OKAY || closed != SyscallReturnCode_OKAY) {
      failed = true;
      break;
    }
  }
  uint32_t remaining = count;
  bool released = count != 2;
  constexpr char readyMarker[] = "KernelLogProbe: READY";
  for (uint32_t iteration = 0; iteration < 1000 && remaining && !failed;
       ++iteration) {
    for (uint32_t i = 0; i < count && !failed; ++i) {
      auto &child = children[i];
      for (;;) {
        uint8_t bytes[129]{};
        uint32_t length = sizeof(bytes) - 1;
        if (UD_SYS_ReadV1(child.source, bytes, &length) != SyscallReturnCode_OKAY) {
          failed = true;
          break;
        }
        if (!length) break;
        if (!released) {
          for (uint32_t j = 0; j < length; ++j) {
            if (bytes[j] == static_cast<uint8_t>(readyMarker[child.readyMatch])) {
              if (++child.readyMatch == sizeof(readyMarker) - 1) {
                child.ready = true;
                child.readyMatch = 0;
              }
            } else {
              child.readyMatch =
                  bytes[j] == static_cast<uint8_t>(readyMarker[0]) ? 1 : 0;
            }
          }
        }
        printf("%s", reinterpret_cast<const char *>(bytes));
      }
      if (failed || child.done) continue;
      uint32_t exitCode = 0;
      const uint32_t status = UD_SYS_WaitProcessV1(child.process, 10, &exitCode);
      if (status == SyscallReturnCode_OKAY) {
        child.done = true;
        --remaining;
        if (exitCode) failed = true;
      } else if (status != SyscallReturnCode_TIMEOUT) {
        failed = true;
      }
    }
    if (!released && children[0].ready && children[1].ready && !failed) {
      const uint8_t start[] = {'g', 'o', '\n'};
      for (uint32_t i = 0; i < count; ++i) {
        uint32_t written = 0;
        if (UD_SYS_WriteV1(children[i].source, start, sizeof(start), &written) !=
                SyscallReturnCode_OKAY ||
            written != sizeof(start))
          failed = true;
      }
      released = !failed;
    }
  }
  if (!remaining && !failed) {
    for (uint32_t i = 0; i < count && !failed; ++i) {
      for (;;) {
        uint8_t bytes[129]{};
        uint32_t length = sizeof(bytes) - 1;
        if (UD_SYS_ReadV1(children[i].source, bytes, &length) !=
            SyscallReturnCode_OKAY) {
          failed = true;
          break;
        }
        if (!length) break;
        printf("%s", reinterpret_cast<const char *>(bytes));
      }
    }
  }
  for (auto &child : children) {
    if (child.process) (void)UD_SYS_CloseV1(child.process);
    if (child.source) (void)UD_SYS_CloseV1(child.source);
    if (child.sink) (void)UD_SYS_CloseV1(child.sink);
  }
  return !remaining && !failed;
}

int capture_child() noexcept {
  if (!capture_group(2, "--snapshot-only")) {
    printf("TaskCapture: FAIL concurrent snapshots\n");
    return 1;
  }
  printf("TaskCapture: PASS concurrent snapshots\n");
  if (!capture_group(1, "")) {
    printf("TaskCapture: FAIL child or TTY capture\n");
    return 1;
  }
  printf("TaskCapture: PASS child stdout\n");
  return 0;
}

}  // namespace

int main(int argc, char **argv) {
#if defined(TASK_CAPTURE_WRAPPER)
  (void)argc;
  (void)argv;
  return capture_child();
#else
  if (argc > 1 && strcmp(argv[1], "--snapshot-only") == 0) {
    HANDLE input = 0;
    uint8_t start[8]{};
    uint32_t length = sizeof(start);
    printf("KernelLogProbe: READY\n");
    if (crt_get_std_handle(StdHandleSelector_Stdin, &input) != 0 ||
        UD_SYS_ReadV1(input, start, &length) != SyscallReturnCode_OKAY ||
        length != 3 || memcmp(start, "go\n", 3) != 0) {
      printf("KernelLogProbe: FAIL concurrent start barrier\n");
      return 1;
    }
    return probe_kernel_log_snapshot() ? 0 : 1;
  }
  Snapshot before{};
  if (!initialize(before)) {
    printf("TaskProbe: FAIL initial snapshot\n");
    return 1;
  }
  int selfIndex = -1;
  for (uint32_t attempt = 0; attempt < 8; ++attempt) {
    if (!capture(before)) {
      printf("TaskProbe: FAIL initial snapshot\n");
      return 1;
    }
    selfIndex = find_self(before);
    if ((before.header.validity & taskmgr::CpuValidity) ||
        before.header.cpuReason !=
            TaskCpuUnavailableReason_CpuCounterDiscontinuity)
      break;
  }
  if (selfIndex < 0 || before.cpuCount != 1 ||
      !(before.header.validity & taskmgr::CpuValidity) ||
      !(before.header.validity & taskmgr::MemoryValidity) ||
      !(before.processes[selfIndex].validity & taskmgr::CpuValidity) ||
      !(before.processes[selfIndex].validity & taskmgr::MemoryValidity)) {
    report("TaskProbe: snapshot validity=", before.header.validity);
    report("TaskProbe: CPU unavailable reason=", before.header.cpuReason);
    report("TaskProbe: memory unavailable reason=", before.header.memoryReason);
    if (before.cpuCount)
      report("TaskProbe: CPU record validity=", before.cpus[0].validity);
    if (selfIndex >= 0)
      report("TaskProbe: process validity=",
             before.processes[selfIndex].validity);
    printf("TaskProbe: FAIL unavailable process/CPU metrics\n");
    return 1;
  }
  const uint32_t pid = before.processes[selfIndex].pid;
  const uint64_t initialBytes = before.processes[selfIndex].physicalBytes;
  const uint64_t initialCpu = before.processes[selfIndex].cpuCycles;
  const uint64_t initialRamUsed = before.header.physicalUsedBytes;
  const uint64_t initialRamFree = before.header.physicalFreeBytes;

  uintptr_t allocation = 0;
  if (UD_SYS_AllocatePagesV1(
          8192, static_cast<MemoryProtectFlags>(MemoryProtectFlags_Read |
                                                MemoryProtectFlags_Write),
          &allocation) != SyscallReturnCode_OKAY ||
      !allocation) {
    printf("TaskProbe: FAIL allocate pages\n");
    return 1;
  }
  if (!capture(before) || find_self(before) < 0 ||
      before.processes[find_self(before)].pid != pid ||
      before.processes[find_self(before)].physicalBytes != initialBytes + 8192) {
    (void)UD_SYS_FreePagesV1(allocation, 8192);
    printf("TaskProbe: FAIL physical allocation delta\n");
    return 1;
  }
  report("TaskProbe: allocated bytes observed=",
         before.processes[find_self(before)].physicalBytes - initialBytes);
  report("TaskProbe: process bytes before allocation=", initialBytes);
  report("TaskProbe: process bytes after allocation=",
         before.processes[find_self(before)].physicalBytes);
  report("TaskProbe: RAM used before allocation=", initialRamUsed);
  report("TaskProbe: RAM used after allocation=", before.header.physicalUsedBytes);
  report("TaskProbe: RAM free before allocation=", initialRamFree);
  report("TaskProbe: RAM free after allocation=", before.header.physicalFreeBytes);

  const uint64_t busyProcessStart =
      before.processes[find_self(before)].cpuCycles;
  const uint64_t busyTotalStart = before.header.sampleCycles;
  volatile uint32_t work = 0;
  for (uint32_t i = 0; i < 12000000; ++i) work = work + i;
  (void)work;
  if (!capture(before) || find_self(before) < 0) {
    (void)UD_SYS_FreePagesV1(allocation, 8192);
    printf("TaskProbe: FAIL busy execution accounting\n");
    return 1;
  }
  const uint64_t busyProcessEnd =
      before.processes[find_self(before)].cpuCycles;
  const uint64_t busyTotalEnd = before.header.sampleCycles;
  const uint64_t busyProcessDelta = busyProcessEnd >= busyProcessStart
      ? busyProcessEnd - busyProcessStart : UINT64_MAX;
  const uint64_t busyTotalDelta = busyTotalEnd >= busyTotalStart
      ? busyTotalEnd - busyTotalStart : 0;
  report("TaskProbe: busy process cycles=", busyProcessDelta);
  report("TaskProbe: busy total cycles denominator=", busyTotalDelta);
  if (busyProcessEnd <= initialCpu || !busyProcessDelta ||
      !busyTotalDelta || busyProcessDelta > busyTotalDelta) {
    (void)UD_SYS_FreePagesV1(allocation, 8192);
    printf("TaskProbe: FAIL busy execution accounting\n");
    return 1;
  }
  printf("TaskProbe: busy execution observed\n");

  HANDLE waitEvent = 0;
  if (UD_SYS_CreateEventV1(EventFlags_ManualReset, &waitEvent) !=
      SyscallReturnCode_OKAY) {
    (void)UD_SYS_FreePagesV1(allocation, 8192);
    printf("TaskProbe: FAIL create wait event\n");
    return 1;
  }
  if (!capture(before)) {
    (void)UD_SYS_CloseV1(waitEvent);
    (void)UD_SYS_FreePagesV1(allocation, 8192);
    printf("TaskProbe: FAIL pre-wait snapshot\n");
    return 1;
  }
  const int beforeWaitIndex = find_self(before);
  const uint64_t beforeWaitCpu = beforeWaitIndex >= 0
      ? before.processes[beforeWaitIndex].cpuCycles : 0;
  const uint64_t beforeWaitTotal = before.header.sampleCycles;
  const uint32_t waitStatus = UD_SYS_WaitForObjectV1(waitEvent, 150);
  const bool waitCaptured = capture(before);
  const int afterWaitIndex = waitCaptured ? find_self(before) : -1;
  const uint64_t processDelta = afterWaitIndex >= 0 &&
      before.processes[afterWaitIndex].cpuCycles >= beforeWaitCpu
      ? before.processes[afterWaitIndex].cpuCycles - beforeWaitCpu : UINT64_MAX;
  const uint64_t totalDelta = before.header.sampleCycles >= beforeWaitTotal
      ? before.header.sampleCycles - beforeWaitTotal : 0;
  report("TaskProbe: blocked process cycles=", processDelta);
  report("TaskProbe: blocked total cycles denominator=", totalDelta);
  (void)UD_SYS_CloseV1(waitEvent);
  if (waitStatus != SyscallReturnCode_TIMEOUT || !waitCaptured ||
      afterWaitIndex < 0 || !totalDelta || processDelta >= totalDelta / 2) {
    (void)UD_SYS_FreePagesV1(allocation, 8192);
    printf("TaskProbe: FAIL blocked-time accounting\n");
    return 1;
  }
  printf("TaskProbe: blocking wait excluded\n");

  const int beforeFreeIndex = find_self(before);
  const uint64_t processBytesBeforeFree = beforeFreeIndex >= 0
      ? before.processes[beforeFreeIndex].physicalBytes : 0;
  const uint64_t ramUsedBeforeFree = before.header.physicalUsedBytes;
  const uint64_t ramFreeBeforeFree = before.header.physicalFreeBytes;
  if (UD_SYS_FreePagesV1(allocation, 8192) != SyscallReturnCode_OKAY ||
      !capture(before)) {
    printf("TaskProbe: FAIL free pages\n");
    return 1;
  }
  const int afterFreeIndex = find_self(before);
  if (afterFreeIndex < 0 ||
      before.processes[afterFreeIndex].physicalBytes != initialBytes) {
    printf("TaskProbe: FAIL physical free delta\n");
    return 1;
  }
  report("TaskProbe: process bytes before free=", processBytesBeforeFree);
  report("TaskProbe: process bytes after free=",
         before.processes[afterFreeIndex].physicalBytes);
  report("TaskProbe: RAM used before free=", ramUsedBeforeFree);
  report("TaskProbe: RAM used after free=", before.header.physicalUsedBytes);
  report("TaskProbe: RAM free before free=", ramFreeBeforeFree);
  report("TaskProbe: RAM free after free=", before.header.physicalFreeBytes);
  printf("TaskProbe: physical free observed\n");
  free(before.cpus);
  free(before.processes);
  free(before.names);
  uintptr_t exitOwnedAllocation = 0;
  if (UD_SYS_AllocatePagesV1(
          4096, static_cast<MemoryProtectFlags>(MemoryProtectFlags_Read |
                                                MemoryProtectFlags_Write),
          &exitOwnedAllocation) != SyscallReturnCode_OKAY ||
      !exitOwnedAllocation) {
    printf("TaskProbe: FAIL exit-owned allocation\n");
    return 1;
  }
  report("TaskProbe: exit-owned allocation bytes=", 4096);
  if (!probe_kernel_log_snapshot()) return 1;
  printf("TaskProbe: PASS real snapshot, busy, block, allocate/free\n");
  return 0;
#endif
}
