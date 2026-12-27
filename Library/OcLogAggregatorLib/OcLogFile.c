/** @file
  Safe file log writing.

  Copyright (c) 2026, amane1234. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Uefi.h>

#include <Library/BaseLib.h>
#include <Library/OcFileLib.h>

#include "OcLogInternal.h"

#define OC_LOG_FILE_BLOCK_SIZE  BASE_4KB

VOID
InternalLogFileUpdate (
  IN     EFI_FILE_PROTOCOL  *FileSystem,
  IN     CONST CHAR16       *FilePath,
  IN     CONST CHAR8        *Buffer,
  IN     UINTN              BufferSize,
  IN     UINTN              WrittenOffset,
  IN OUT UINTN              *FlushedOffset
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *File;
  UINTN              Start;
  UINTN              Size;
  UINTN              WrittenSize;

  //
  // Zero means that the file has not been fully written yet.
  //
  if (*FlushedOffset != 0) {
    if (*FlushedOffset == WrittenOffset) {
      return;
    }

    //
    // Overwrite only the changed blocks. The file keeps its size, so no FAT
    // allocation happens, and it is closed to survive a hang right after.
    //
    Start = *FlushedOffset & ~(UINTN)(OC_LOG_FILE_BLOCK_SIZE - 1);
    Size  = MIN (ALIGN_VALUE (WrittenOffset, OC_LOG_FILE_BLOCK_SIZE), BufferSize) - Start;

    Status = FileSystem->Open (
                           FileSystem,
                           &File,
                           (CHAR16 *)FilePath,
                           EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
                           0
                           );
    if (!EFI_ERROR (Status)) {
      WrittenSize = Size;
      Status      = File->SetPosition (File, Start);
      if (!EFI_ERROR (Status)) {
        Status = File->Write (File, &WrittenSize, (VOID *)&Buffer[Start]);
      }

      File->Close (File);

      if (!EFI_ERROR (Status) && (WrittenSize == Size)) {
        *FlushedOffset = WrittenOffset;
        return;
      }
    }

    *FlushedOffset = 0;
  }

  Status = OcSetFileData (FileSystem, FilePath, Buffer, (UINT32)BufferSize);
  if (!EFI_ERROR (Status)) {
    *FlushedOffset = WrittenOffset;
  }
}
