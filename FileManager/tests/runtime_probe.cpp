#include <userspace.h>
#include <undos/syscalls.h>
#include <undoscrt/string.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>

static void report(const char *message) {
  (void) UD_SYS_PrintV1(message);
  puts(message);
  fflush(stdout);
}

static uintptr_t delete_path(const char *path) {
  HANDLE file{};
  const auto opened = UD_SYS_OpenV1(path, FileOpenMode_Delete, &file);
  if (opened != SyscallReturnCode_OKAY) return opened;
  const auto status = UD_SYS_DeleteFileByHandleV1(file);
  const auto closed = UD_SYS_CloseV1(file);
  return status == SyscallReturnCode_OKAY ? closed : status;
}

static uintptr_t create_directory(const char *path) {
  HANDLE directory{};
  const auto status = UD_SYS_OpenV1(path,
      static_cast<FileOpenMode>(FileOpenMode_Write | FileOpenMode_CreateDirectory), &directory);
  return status == SyscallReturnCode_OKAY ? UD_SYS_CloseV1(directory) : status;
}

#define CHECK(expression) do { if (!(expression)) { report("FileManager probe: FAIL " #expression); return 1; } } while (false)

extern "C" int main(int argc, char **argv) {
  CHECK(mkdir("/CLIBTEST", 0700) == 0);
  CHECK(mkdir("/CLIBTEST", 0700) == -1 && errno == EEXIST);
  struct stat libcInfo{};
  CHECK(stat("/CLIBTEST", &libcInfo) == 0 && S_ISDIR(libcInfo.st_mode));
  HANDLE libcFile{};
  const auto createMode = static_cast<FileOpenMode>(FileOpenMode_Write | FileOpenMode_Create |
                                                    FileOpenMode_Exclusive);
  CHECK(UD_SYS_OpenV1("/CLIBTEST/FILE", createMode, &libcFile) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(libcFile) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/CLIBTEST/DEST", createMode, &libcFile) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(libcFile) == SyscallReturnCode_OKAY);
  CHECK(stat("/CLIBTEST/FILE", &libcInfo) == 0 && S_ISREG(libcInfo.st_mode));
  DIR *libcDirectory = opendir("/CLIBTEST");
  CHECK(libcDirectory);
  unsigned libcCount = 0;
  while (readdir(libcDirectory)) ++libcCount;
  CHECK(libcCount == 2 && closedir(libcDirectory) == 0);
  CHECK(rename("/CLIBTEST/FILE", "/CLIBTEST/DEST") == -1 && errno == ENOSYS);
  CHECK(stat("/CLIBTEST/FILE", &libcInfo) == 0);
  CHECK(stat("/CLIBTEST/DEST", &libcInfo) == 0);
  CHECK(rename("/CLIBTEST/FILE", "/CLIBTEST/RENAMED") == 0);
  CHECK(remove("/CLIBTEST/RENAMED") == 0 && remove("/CLIBTEST/DEST") == 0);
  CHECK(mkdir("/CLIBTEST/SUB", 0) == 0);
  CHECK(rename("/CLIBTEST/SUB", "/CLIBTEST/SUB2") == 0);
  CHECK(remove("/CLIBTEST/SUB2") == 0 && remove("/CLIBTEST") == 0);
  HANDLE directory{}, source{}, copy{};
  FileInformation information{};
  uint32_t found = 0, length = 0;
  CHECK(UD_SYS_ReadDirectoryV1(UINT32_MAX, 0, nullptr, &length, &information, &found) == SyscallReturnCode_INVALID_ARGUMENT);
  CHECK(UD_SYS_GetFileInformationV1(UINT32_MAX, &information) == SyscallReturnCode_INVALID_ARGUMENT);
  CHECK(UD_SYS_DeleteFileByHandleV1(UINT32_MAX) == SyscallReturnCode_INVALID_ARGUMENT);
  CHECK(delete_path("/") == SyscallReturnCode_ACCESS_DENIED);
  char oversizedPath[257];
  oversizedPath[0] = '/';
  for (size_t i = 1; i < sizeof(oversizedPath) - 1; ++i) oversizedPath[i] = 'a';
  oversizedPath[sizeof(oversizedPath) - 1] = 0;
  CHECK(UD_SYS_OpenV1(oversizedPath, FileOpenMode_Read, &copy) == SyscallReturnCode_INVALID_SIZE);
  char mountPath[256]{}, reportedPath[256]{}, label[32]{}, fileSystem[16]{};
  uint32_t mountLength = sizeof(mountPath), present = 0;
  CHECK(UD_SYS_QueryMountV1(0, mountPath, &mountLength, &present) == SyscallReturnCode_OKAY);
  CHECK(present == 1);
  CHECK(UD_SYS_OpenV1(mountPath, FileOpenMode_Mount, &copy) == SyscallReturnCode_INVALID_ARGUMENT);
  CHECK(UD_SYS_OpenV1(mountPath, static_cast<FileOpenMode>(FileOpenMode_Read | FileOpenMode_Mount),
                      &copy) == SyscallReturnCode_OKAY);
  uint32_t pathLength = sizeof(reportedPath), labelLength = sizeof(label), fsLength = sizeof(fileSystem);
  uint32_t serial = 0, componentLength = 0;
  VolumeFlags volumeFlags{};
  CHECK(UD_SYS_GetVolumeInformationV1(copy, reportedPath, &pathLength, label, &labelLength,
      fileSystem, &fsLength, &serial, &componentLength, &volumeFlags) == SyscallReturnCode_OKAY);
  CHECK(!strcmp(mountPath, reportedPath) && pathLength == mountLength);
  CHECK(fileSystem[0] && componentLength);
  CHECK(UD_SYS_SyncV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  errno = 0;
  sync();
  CHECK(errno == 0);
  CHECK(UD_SYS_OpenV1("/System", static_cast<FileOpenMode>(FileOpenMode_Read | FileOpenMode_Mount),
                      &copy) == SyscallReturnCode_NOT_FOUND);
  CHECK(UD_SYS_OpenV1("/System", FileOpenMode_Read, &copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_GetVolumeInformationV1(copy, reportedPath, &pathLength, label, &labelLength,
      fileSystem, &fsLength, &serial, &componentLength, &volumeFlags) != SyscallReturnCode_OKAY);
  CHECK(UD_SYS_SyncV1(copy) == SyscallReturnCode_ACCESS_DENIED);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(create_directory("relative") == SyscallReturnCode_INVALID_ARGUMENT);
  CHECK(UD_SYS_OpenV1("/BAD", FileOpenMode_CreateDirectory, &copy) == SyscallReturnCode_INVALID_ARGUMENT);
  CHECK(create_directory("/MISSING/CHILD") == SyscallReturnCode_NOT_FOUND);
  CHECK(UD_SYS_MoveFileV1(UINT32_MAX, UINT32_MAX, "destination",
                          static_cast<FileMoveFlags>(0)) != SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/System", FileOpenMode_Read, &directory) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_GetFileInformationV1(directory, &information) == SyscallReturnCode_OKAY);
  CHECK(information.attributes & 16);
  CHECK(UD_SYS_ReadDirectoryV1(directory, 0, nullptr, &length, &information, &found) == SyscallReturnCode_OKAY);
  CHECK(found == 1 && length > 1 && length <= 256);
  char guard[] = {'x', 'y'};
  length = 1;
  CHECK(UD_SYS_ReadDirectoryV1(directory, 0, guard, &length, &information, &found) == SyscallReturnCode_INVALID_SIZE);
  CHECK(guard[0] == 'x' && guard[1] == 'y');
  char name[256]{};
  length = sizeof(name);
  CHECK(UD_SYS_ReadDirectoryV1(directory, 0, name, &length, &information, &found) == SyscallReturnCode_OKAY);
  CHECK(found == 1 && name[0] && name[length - 1] == 0);
  CHECK(UD_SYS_CloseV1(directory) == SyscallReturnCode_OKAY);
  CHECK(create_directory("/FMPROBE") == SyscallReturnCode_OKAY);
  CHECK(create_directory("/FMPROBE") == SyscallReturnCode_ALREADY_EXISTS);
  CHECK(UD_SYS_OpenV1("/FMPROBE/NEW",
      static_cast<FileOpenMode>(FileOpenMode_Write | FileOpenMode_CreateDirectory | FileOpenMode_Read |
                                FileOpenMode_SetBasicInformation | FileOpenMode_Rename | FileOpenMode_Delete),
      &source) == SyscallReturnCode_OKAY);
  length = 0;
  CHECK(UD_SYS_ReadDirectoryV1(source, 0, nullptr, &length, &information, &found) == SyscallReturnCode_OKAY);
  const BasicFileInformation directoryBasic{.attributes = 2};
  CHECK(UD_SYS_SetBasicFileInformationByHandleV1(source, FileBasicField_Attributes, &directoryBasic) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE", FileOpenMode_Rename, &directory) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_MoveFileV1(source, directory, "NEWNAME", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_DeleteFileByHandleV1(source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(directory) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/System/PROGMAN.INI", FileOpenMode_Read, &source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/COPY.INI",
                      static_cast<FileOpenMode>(FileOpenMode_Write | FileOpenMode_Create | FileOpenMode_Exclusive),
                      &copy) == SyscallReturnCode_OKAY);
  for (;;) {
    uint8_t bytes[512]{};
    uint32_t count = sizeof(bytes);
    CHECK(UD_SYS_ReadV1(source, bytes, &count) == SyscallReturnCode_OKAY);
    if (!count) break;
    uint32_t offset = 0;
    while (offset < count) {
      uint32_t written = 0;
      CHECK(UD_SYS_WriteV1(copy, bytes + offset, count - offset, &written) == SyscallReturnCode_OKAY);
      CHECK(written && written <= count - offset);
      offset += written;
    }
  }
  CHECK(UD_SYS_SyncV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/System/PROGMAN.INI", FileOpenMode_Read, &source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/COPY.INI", FileOpenMode_Read, &copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_GetFileInformationV1(source, &information) == SyscallReturnCode_OKAY);
  const uint64_t size = information.size;
  CHECK(UD_SYS_GetFileInformationV1(copy, &information) == SyscallReturnCode_OKAY);
  CHECK(information.size == size);
  uint64_t total = 0;
  for (;;) {
    uint8_t a[512]{}, b[512]{};
    uint32_t n = sizeof(a), m = sizeof(b);
    CHECK(UD_SYS_ReadV1(source, a, &n) == SyscallReturnCode_OKAY);
    CHECK(UD_SYS_ReadV1(copy, b, &m) == SyscallReturnCode_OKAY);
    CHECK(n == m);
    CHECK(!memcmp(a, b, n));
    total += n;
    if (!n) break;
  }
  CHECK(total == size);
  CHECK(UD_SYS_CloseV1(source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/COPY.INI", FileOpenMode_SetBasicInformation, &copy) == SyscallReturnCode_OKAY);
  const BasicFileInformation basic{.attributes = 2,
      .creationTime = 132958711800000000ULL, .lastAccessTime = 132958368000000000ULL,
      .lastWriteTime = 132958711800000000ULL};
  CHECK(UD_SYS_SetBasicFileInformationByHandleV1(
      copy, static_cast<FileBasicField>(FileBasicField_Attributes | FileBasicField_CreationTime |
                                        FileBasicField_LastAccessTime | FileBasicField_LastWriteTime),
      &basic) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/COPY.INI", FileOpenMode_Read, &copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_GetFileInformationV1(copy, &information) == SyscallReturnCode_OKAY);
  CHECK(information.attributes & 2);
  CHECK(information.creationTime == ((0x54a1u << 16) | 0x4c20u));
  CHECK(information.lastAccessTime == 0x54a10000u);
  CHECK(information.lastWriteTime == information.creationTime);
  CHECK(UD_SYS_SetBasicFileInformationByHandleV1(copy, FileBasicField_Attributes, &basic) == SyscallReturnCode_ACCESS_DENIED);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/COPY.INI", FileOpenMode_SetBasicInformation, &copy) == SyscallReturnCode_OKAY);
  auto invalidBasic = basic;
  invalidBasic.lastAccessTime |= 1;
  CHECK(UD_SYS_SetBasicFileInformationByHandleV1(copy, FileBasicField_LastAccessTime, &invalidBasic) == SyscallReturnCode_INVALID_ARGUMENT);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/TAKEN.INI",
                      static_cast<FileOpenMode>(FileOpenMode_Write | FileOpenMode_Create | FileOpenMode_Exclusive),
                      &copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/COPY.INI", FileOpenMode_Rename, &source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE", FileOpenMode_Rename, &directory) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_MoveFileV1(source, directory, "TAKEN.INI", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_ALREADY_EXISTS);
  CHECK(UD_SYS_MoveFileV1(source, directory, "TAKEN.INI", FileMoveFlags_ReplaceExisting) == SyscallReturnCode_UNSUPPORTED);
  CHECK(UD_SYS_OpenV1("/FMPROBE/COPY.INI", FileOpenMode_Read, &copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_MoveFileV1(source, directory, "RENAMED.INI", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_RESOURCE_CONFLICT);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_MoveFileV1(source, directory, "../BAD", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_INVALID_ARGUMENT);
  CHECK(UD_SYS_MoveFileV1(source, directory, "RENAMED.INI", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(directory) == SyscallReturnCode_OKAY);
  CHECK(create_directory("/FMPROBE/SUBDIR") == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/RENAMED.INI", FileOpenMode_Rename, &source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/SUBDIR", FileOpenMode_Rename, &directory) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_MoveFileV1(source, directory, "MOVED.INI", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(directory) == SyscallReturnCode_OKAY);
  CHECK(create_directory("/FMPROBE/TREE") == SyscallReturnCode_OKAY);
  CHECK(create_directory("/FMPROBE/TREE/KID") == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/TREE", FileOpenMode_Rename, &source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/TREE/KID", FileOpenMode_Rename, &directory) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_MoveFileV1(source, directory, "TREE", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_INVALID_ARGUMENT);
  CHECK(UD_SYS_CloseV1(directory) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/SUBDIR", FileOpenMode_Rename, &directory) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/TREE/KID", FileOpenMode_Read, &copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_MoveFileV1(source, directory, "TREE", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_RESOURCE_CONFLICT);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/TAKEN.INI", FileOpenMode_Read, &copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_MoveFileV1(source, directory, "TREE", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(directory) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/SUBDIR/TREE/KID", FileOpenMode_Read, &copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  if (argc > 1 && !strcmp(argv[1], "alias")) {
    CHECK(create_directory("/LFN Handle Test/TREE") == SyscallReturnCode_OKAY);
    CHECK(create_directory("/LFN Handle Test/TREE/KID") == SyscallReturnCode_OKAY);
    CHECK(UD_SYS_OpenV1("/LFNHAN~1/TREE",
                        static_cast<FileOpenMode>(FileOpenMode_Rename | FileOpenMode_Delete),
                        &source) == SyscallReturnCode_OKAY);
    CHECK(UD_SYS_OpenV1("/FMPROBE/SUBDIR", FileOpenMode_Rename, &directory) == SyscallReturnCode_OKAY);
    CHECK(UD_SYS_OpenV1("/LFN Handle Test/TREE/KID", FileOpenMode_Read, &copy) == SyscallReturnCode_OKAY);
    CHECK(UD_SYS_MoveFileV1(source, directory, "ALIAS", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_RESOURCE_CONFLICT);
    CHECK(UD_SYS_DeleteFileByHandleV1(source) == SyscallReturnCode_RESOURCE_CONFLICT);
    CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
    CHECK(UD_SYS_DeleteFileByHandleV1(source) == SyscallReturnCode_ACCESS_DENIED);
    CHECK(UD_SYS_MoveFileV1(source, directory, "ALIAS", static_cast<FileMoveFlags>(0)) == SyscallReturnCode_OKAY);
    CHECK(UD_SYS_CloseV1(source) == SyscallReturnCode_OKAY);
    CHECK(UD_SYS_CloseV1(directory) == SyscallReturnCode_OKAY);
    CHECK(delete_path("/FMPROBE/SUBDIR/ALIAS/KID") == SyscallReturnCode_OKAY);
    CHECK(delete_path("/FMPROBE/SUBDIR/ALIAS") == SyscallReturnCode_OKAY);
    report("FileManager probe: alias checked");
  }
  CHECK(delete_path("/FMPROBE") != SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/TAKEN.INI", FileOpenMode_Read, &copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_DeleteFileByHandleV1(copy) == SyscallReturnCode_ACCESS_DENIED);
  CHECK(UD_SYS_OpenV1("/FMPROBE/TAKEN.INI",
                      static_cast<FileOpenMode>(FileOpenMode_Read | FileOpenMode_Delete),
                      &source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_DeleteFileByHandleV1(source) == SyscallReturnCode_RESOURCE_CONFLICT);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_DeleteFileByHandleV1(source) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_DeleteFileByHandleV1(source) != SyscallReturnCode_OKAY);
  uint8_t byte{};
  uint32_t byteCount = 1;
  CHECK(UD_SYS_ReadV1(source, &byte, &byteCount) != SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/TAKEN.INI",
                      static_cast<FileOpenMode>(FileOpenMode_Write | FileOpenMode_Create | FileOpenMode_Exclusive),
                      &copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(source) == SyscallReturnCode_OKAY);
  CHECK(delete_path("/FMPROBE/TAKEN.INI") == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/PARTIAL",
                      static_cast<FileOpenMode>(FileOpenMode_Write | FileOpenMode_Create |
                                                FileOpenMode_Exclusive | FileOpenMode_Delete),
                      &copy) == SyscallReturnCode_OKAY);
  uint32_t written = 0;
  CHECK(UD_SYS_WriteV1(copy, &byte, 1, &written) == SyscallReturnCode_OKAY && written == 1);
  CHECK(UD_SYS_DeleteFileByHandleV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_WriteV1(copy, &byte, 1, &written) != SyscallReturnCode_OKAY);
  CHECK(UD_SYS_CloseV1(copy) == SyscallReturnCode_OKAY);
  CHECK(UD_SYS_OpenV1("/FMPROBE/PARTIAL", FileOpenMode_Read, &copy) == SyscallReturnCode_NOT_FOUND);
  CHECK(delete_path("/FMPROBE/SUBDIR/MOVED.INI") == SyscallReturnCode_OKAY);
  CHECK(delete_path("/FMPROBE/SUBDIR/TREE/KID") == SyscallReturnCode_OKAY);
  CHECK(delete_path("/FMPROBE/SUBDIR/TREE") == SyscallReturnCode_OKAY);
  CHECK(delete_path("/FMPROBE/SUBDIR") == SyscallReturnCode_OKAY);
  CHECK(delete_path("/FMPROBE") == SyscallReturnCode_OKAY);
  report("FileManager probe: PASS");
  return 0;
}
