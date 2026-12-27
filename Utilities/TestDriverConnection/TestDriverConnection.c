/** @file
  Test which handles OcConnectDrivers connects.

  Copyright (c) 2026, amane1234. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Uefi.h>

#include <Library/MemoryAllocationLib.h>
#include <Library/OcDriverConnectionLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include <stdio.h>
#include <string.h>

#define CHECK(Expr)                                       \
  do {                                                    \
    if (!(Expr)) {                                        \
      printf ("FAIL line %d: %s\n", __LINE__, #Expr);     \
      ++mFailures;                                        \
    }                                                     \
  } while (0)

//
// Not part of the userspace globals, referenced by the library.
//
EFI_GUID  gEfiPlatformDriverOverrideProtocolGuid;

#define HANDLE_COUNT  6
#define HANDLE(Index)  ((EFI_HANDLE)(UINTN)((Index) + 1))
#define INDEX(Handle)  ((UINTN)(Handle) - 1)

STATIC UINT32   mFailures;
STATIC BOOLEAN  mIsChild[HANDLE_COUNT];
STATIC UINT32   mConnected;
STATIC UINT32   mConnectCalls;
STATIC UINT32   mScannedHandles;

STATIC
EFI_STATUS
EFIAPI
FakeLocateHandleBuffer (
  IN     EFI_LOCATE_SEARCH_TYPE  SearchType,
  IN     EFI_GUID                *Protocol,
  IN     VOID                    *SearchKey,
  OUT    UINTN                   *NoHandles,
  OUT    EFI_HANDLE              **Buffer
  )
{
  UINTN  Index;

  *Buffer = AllocatePool (HANDLE_COUNT * sizeof (**Buffer));
  for (Index = 0; Index < HANDLE_COUNT; ++Index) {
    (*Buffer)[Index] = HANDLE (Index);
  }

  *NoHandles = HANDLE_COUNT;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
FakeProtocolsPerHandle (
  IN  EFI_HANDLE  Handle,
  OUT EFI_GUID    ***ProtocolBuffer,
  OUT UINTN       *ProtocolBufferCount
  )
{
  ++mScannedHandles;
  *ProtocolBuffer      = AllocateZeroPool (sizeof (**ProtocolBuffer));
  *ProtocolBufferCount = 1;
  return EFI_SUCCESS;
}

//
// Every child is recorded on the first handle, as its bus driver opened it.
//
STATIC
EFI_STATUS
EFIAPI
FakeOpenProtocolInformation (
  IN  EFI_HANDLE                           Handle,
  IN  EFI_GUID                             *Protocol,
  OUT EFI_OPEN_PROTOCOL_INFORMATION_ENTRY  **EntryBuffer,
  OUT UINTN                                *EntryCount
  )
{
  UINTN  Index;

  *EntryBuffer = AllocateZeroPool (HANDLE_COUNT * sizeof (**EntryBuffer));
  *EntryCount  = 0;

  if (INDEX (Handle) == 0) {
    for (Index = 0; Index < HANDLE_COUNT; ++Index) {
      if (mIsChild[Index]) {
        (*EntryBuffer)[*EntryCount].ControllerHandle = HANDLE (Index);
        (*EntryBuffer)[*EntryCount].Attributes       = EFI_OPEN_PROTOCOL_BY_CHILD_CONTROLLER;
        ++*EntryCount;
      }
    }
  }

  return EFI_SUCCESS;
}

//
// Connecting handle 0 makes 1 and 3 its children, connecting 2 makes 4 one.
//
STATIC
EFI_STATUS
EFIAPI
FakeConnectController (
  IN EFI_HANDLE                ControllerHandle,
  IN EFI_HANDLE                *DriverImageHandle    OPTIONAL,
  IN EFI_DEVICE_PATH_PROTOCOL  *RemainingDevicePath  OPTIONAL,
  IN BOOLEAN                   Recursive
  )
{
  ++mConnectCalls;
  mConnected |= 1U << INDEX (ControllerHandle);

  if (INDEX (ControllerHandle) == 0) {
    mIsChild[1] = TRUE;
    mIsChild[3] = TRUE;
  } else if (INDEX (ControllerHandle) == 2) {
    mIsChild[4] = TRUE;
  }

  return EFI_SUCCESS;
}

int
ENTRY_POINT (
  VOID
  )
{
  gBS->LocateHandleBuffer      = FakeLocateHandleBuffer;
  gBS->ProtocolsPerHandle      = FakeProtocolsPerHandle;
  gBS->OpenProtocolInformation = FakeOpenProtocolInformation;
  gBS->ConnectController       = FakeConnectController;

  //
  // Children appearing during the connection are not connected again.
  //
  CHECK (OcConnectDrivers () == EFI_SUCCESS);
  CHECK (mConnected == (BIT0 | BIT2 | BIT5));
  CHECK (mConnectCalls == 3);
  //
  // Initial scan and one after each of the first two connections,
  // plus none after the last handle.
  //
  CHECK (mScannedHandles == 3 * HANDLE_COUNT);

  //
  // With everything already connected one scan is enough for all children.
  //
  mConnected      = 0;
  mConnectCalls   = 0;
  mScannedHandles = 0;
  memset (mIsChild, TRUE, sizeof (mIsChild));
  CHECK (OcConnectDrivers () == EFI_SUCCESS);
  CHECK (mConnectCalls == 0);
  CHECK (mScannedHandles == HANDLE_COUNT);

  if (mFailures != 0) {
    printf ("%u checks failed\n", mFailures);
    return 1;
  }

  printf ("All driver connection tests passed\n");
  return 0;
}
