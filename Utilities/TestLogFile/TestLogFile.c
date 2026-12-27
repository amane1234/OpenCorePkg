/** @file
  Test that the safe file log keeps the file identical to the log buffer.

  Copyright (c) 2026, amane1234. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Uefi.h>

#include <Library/OcFileLib.h>

#include <stdio.h>
#include <string.h>

#include "../../Library/OcLogAggregatorLib/OcLogInternal.h"

#define CHECK(Expr)                                       \
  do {                                                    \
    if (!(Expr)) {                                        \
      printf ("FAIL line %d: %s\n", __LINE__, #Expr);     \
      ++mFailures;                                        \
    }                                                     \
  } while (0)

#define BUFFER_SIZE  BASE_256KB

STATIC UINT32   mFailures;
STATIC CHAR8    mBuffer[BUFFER_SIZE];
STATIC CHAR8    mDisk[BUFFER_SIZE];
STATIC BOOLEAN  mExists;
STATIC BOOLEAN  mFailWrite;
STATIC UINT64   mPosition;
STATIC UINTN    mLastStart;
STATIC UINTN    mLastSize;
STATIC UINT32   mFullWrites;
STATIC UINT32   mPartWrites;
STATIC UINT32   mOpenFiles;

EFI_STATUS
OcSetFileData (
  IN EFI_FILE_PROTOCOL  *WritableFs OPTIONAL,
  IN CONST CHAR16       *FileName,
  IN CONST VOID         *Buffer,
  IN UINT32             Size
  )
{
  if (mFailWrite) {
    return EFI_DEVICE_ERROR;
  }

  memcpy (mDisk, Buffer, Size);
  mExists = TRUE;
  ++mFullWrites;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FakeClose (
  IN EFI_FILE_PROTOCOL  *This
  )
{
  --mOpenFiles;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FakeSetPosition (
  IN EFI_FILE_PROTOCOL  *This,
  IN UINT64             Position
  )
{
  mPosition = Position;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FakeWrite (
  IN     EFI_FILE_PROTOCOL  *This,
  IN OUT UINTN              *BufferSize,
  IN     VOID               *Buffer
  )
{
  //
  // Truncated write, which some drivers report as success.
  //
  if (mFailWrite) {
    *BufferSize /= 2;
    return EFI_SUCCESS;
  }

  CHECK (mPosition + *BufferSize <= BUFFER_SIZE);
  memcpy (&mDisk[mPosition], Buffer, *BufferSize);
  mLastStart = (UINTN)mPosition;
  mLastSize  = *BufferSize;
  ++mPartWrites;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FakeOpen (
  IN  EFI_FILE_PROTOCOL  *This,
  OUT EFI_FILE_PROTOCOL  **NewHandle,
  IN  CHAR16             *FileName,
  IN  UINT64             OpenMode,
  IN  UINT64             Attributes
  )
{
  STATIC EFI_FILE_PROTOCOL  File = {
    .Close       = FakeClose,
    .SetPosition = FakeSetPosition,
    .Write       = FakeWrite
  };

  CHECK ((OpenMode & EFI_FILE_MODE_CREATE) == 0);

  if (!mExists) {
    return EFI_NOT_FOUND;
  }

  *NewHandle = &File;
  ++mOpenFiles;
  return EFI_SUCCESS;
}

STATIC EFI_FILE_PROTOCOL  mFs = {
  .Open = FakeOpen
};

STATIC UINTN  mWritten;
STATIC UINTN  mFlushed;

STATIC
VOID
Update (
  VOID
  )
{
  InternalLogFileUpdate (&mFs, L"log.txt", mBuffer, BUFFER_SIZE, mWritten, &mFlushed);
  CHECK (mOpenFiles == 0);
}

STATIC
VOID
Append (
  IN UINTN  Length
  )
{
  memset (&mBuffer[mWritten], 'a' + (int)(Length % 26), Length);
  mWritten += Length;
  Update ();
}

STATIC
BOOLEAN
DiskMatches (
  VOID
  )
{
  return memcmp (mBuffer, mDisk, BUFFER_SIZE) == 0;
}

int
ENTRY_POINT (
  VOID
  )
{
  //
  // File is created whole, then only changed blocks are written.
  //
  Append (100);
  CHECK ((mFullWrites == 1) && (mPartWrites == 0) && DiskMatches ());

  Append (100);
  CHECK ((mFullWrites == 1) && (mLastStart == 0) && (mLastSize == BASE_4KB) && DiskMatches ());

  Update ();
  CHECK (mPartWrites == 1);

  //
  // Line crossing a block boundary.
  //
  Append (BASE_4KB - 250);
  Append (100);
  CHECK ((mLastStart == 0) && (mLastSize == 2 * BASE_4KB) && DiskMatches ());

  //
  // Lines batched at high TPL and exact block boundaries.
  //
  mWritten += 3 * BASE_4KB;
  memset (&mBuffer[mWritten - 3 * BASE_4KB], 'x', 3 * BASE_4KB);
  Append (2 * BASE_4KB - mWritten % BASE_4KB);
  CHECK (DiskMatches ());

  //
  // Failed partial write is retried as a whole file.
  //
  mFailWrite = TRUE;
  Append (10);
  CHECK ((mFlushed == 0) && !DiskMatches ());
  mFailWrite = FALSE;
  Append (10);
  CHECK ((mFullWrites == 2) && DiskMatches ());

  //
  // Removed file is created again.
  //
  mExists = FALSE;
  memset (mDisk, 0, sizeof (mDisk));
  Append (10);
  CHECK ((mFullWrites == 3) && DiskMatches ());

  //
  // Fill the buffer up to the last byte before the terminator.
  //
  while (mWritten < BUFFER_SIZE - 1) {
    Append (MIN (997, BUFFER_SIZE - 1 - mWritten));
    CHECK (DiskMatches ());
  }

  CHECK (mFullWrites == 3);

  if (mFailures != 0) {
    printf ("%u checks failed\n", mFailures);
    return 1;
  }

  printf ("All log file tests passed\n");
  return 0;
}
