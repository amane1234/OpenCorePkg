/** @file
  Test switching between firmware and patched ACPI tables.

  Copyright (c) 2026, amane1234. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Uefi.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/OcAcpiLib.h>

#include <stdio.h>
#include <string.h>

#define CHECK(Expr)                                       \
  do {                                                    \
    if (!(Expr)) {                                        \
      printf ("FAIL line %d: %s\n", __LINE__, #Expr);     \
      ++mFailures;                                        \
    }                                                     \
  } while (0)

#define SSDT_SIZE  64

typedef struct {
  EFI_ACPI_6_2_ROOT_SYSTEM_DESCRIPTION_POINTER    Rsdp;
  struct {
    EFI_ACPI_DESCRIPTION_HEADER    Header;
    UINT32                         Tables[3];
  } Rsdt;
  struct {
    EFI_ACPI_DESCRIPTION_HEADER    Header;
    UINT64                         Tables[3];
  } Xsdt;
  EFI_ACPI_6_2_FIXED_ACPI_DESCRIPTION_TABLE       Fadt;
  EFI_ACPI_6_2_FIRMWARE_ACPI_CONTROL_STRUCTURE    Facs;
  UINT8                                           Dsdt[128];
  UINT8                                           Ssdt[SSDT_SIZE];
} TEST_FIRMWARE;

STATIC UINT32                  mFailures;
STATIC TEST_FIRMWARE           mFirmware;
STATIC TEST_FIRMWARE           mOriginal;
STATIC TEST_FIRMWARE           mPatched;
STATIC EFI_ACPI_COMMON_HEADER  *mTables[3];

STATIC
VOID
InitHeader (
  OUT VOID    *Table,
  IN  UINT32  Signature,
  IN  UINT32  Length
  )
{
  ((EFI_ACPI_DESCRIPTION_HEADER *)Table)->Signature = Signature;
  ((EFI_ACPI_DESCRIPTION_HEADER *)Table)->Length    = Length;
}

STATIC
VOID
InitFirmware (
  OUT OC_ACPI_CONTEXT  *Context
  )
{
  memset (&mFirmware, 0x5A, sizeof (mFirmware));

  mFirmware.Rsdp.Revision    = 2;
  mFirmware.Rsdp.Length      = sizeof (mFirmware.Rsdp);
  mFirmware.Rsdp.RsdtAddress = 0x1000;
  mFirmware.Rsdp.XsdtAddress = 0x2000;

  InitHeader (&mFirmware.Rsdt, EFI_ACPI_6_2_ROOT_SYSTEM_DESCRIPTION_TABLE_SIGNATURE, sizeof (mFirmware.Rsdt));
  InitHeader (&mFirmware.Xsdt, EFI_ACPI_6_2_EXTENDED_SYSTEM_DESCRIPTION_TABLE_SIGNATURE, sizeof (mFirmware.Xsdt));
  InitHeader (&mFirmware.Fadt, EFI_ACPI_6_2_FIXED_ACPI_DESCRIPTION_TABLE_SIGNATURE, sizeof (mFirmware.Fadt));
  InitHeader (&mFirmware.Dsdt, EFI_ACPI_6_2_DIFFERENTIATED_SYSTEM_DESCRIPTION_TABLE_SIGNATURE, sizeof (mFirmware.Dsdt));
  InitHeader (&mFirmware.Ssdt, EFI_ACPI_6_2_SECONDARY_SYSTEM_DESCRIPTION_TABLE_SIGNATURE, sizeof (mFirmware.Ssdt));

  mFirmware.Facs.Length        = sizeof (mFirmware.Facs);
  mFirmware.Fadt.XFirmwareCtrl = (UINT64)(UINTN)&mFirmware.Facs;

  //
  // Some firmware expose the same table more than once.
  //
  mTables[0] = (EFI_ACPI_COMMON_HEADER *)&mFirmware.Fadt;
  mTables[1] = (EFI_ACPI_COMMON_HEADER *)&mFirmware.Ssdt;
  mTables[2] = (EFI_ACPI_COMMON_HEADER *)&mFirmware.Fadt;

  ZeroMem (Context, sizeof (*Context));
  Context->Rsdp           = &mFirmware.Rsdp;
  Context->Rsdt           = (OC_ACPI_6_2_ROOT_SYSTEM_DESCRIPTION_TABLE *)&mFirmware.Rsdt;
  Context->Xsdt           = (OC_ACPI_6_2_EXTENDED_SYSTEM_DESCRIPTION_TABLE *)&mFirmware.Xsdt;
  Context->Fadt           = &mFirmware.Fadt;
  Context->Dsdt           = (EFI_ACPI_DESCRIPTION_HEADER *)mFirmware.Dsdt;
  Context->Tables         = mTables;
  Context->NumberOfTables = ARRAY_SIZE (mTables);

  memcpy (&mOriginal, &mFirmware, sizeof (mFirmware));
}

STATIC
VOID
ModifyFirmware (
  VOID
  )
{
  mFirmware.Rsdp.RsdtAddress       = 0x3000;
  mFirmware.Rsdp.XsdtAddress       = 0x4000;
  mFirmware.Rsdt.Header.OemTableId = 1;
  mFirmware.Xsdt.Header.OemTableId = 2;
  mFirmware.Fadt.Flags             = 3;
  mFirmware.Facs.HardwareSignature = 0;
  mFirmware.Dsdt[100]              = 4;

  memcpy (&mPatched, &mFirmware, sizeof (mFirmware));
}

STATIC
VOID
PrepareState (
  OUT OC_ACPI_STATE  *State
  )
{
  OC_ACPI_CONTEXT  Context;

  InitFirmware (&Context);
  CHECK (AcpiStateSave (&Context, State) == EFI_SUCCESS);
  ModifyFirmware ();
  CHECK (AcpiStateCommit (State) == EFI_SUCCESS);
  CHECK (State->IsPatched);
  CHECK (memcmp (&mFirmware, &mPatched, sizeof (mFirmware)) == 0);
}

STATIC
VOID
TestRepeatedSwitch (
  VOID
  )
{
  OC_ACPI_STATE  State;
  UINT32         Index;

  PrepareState (&State);

  //
  // RSDP, RSDT, XSDT, DSDT, FADT, and FACS. SSDT is unchanged and must be dropped.
  //
  CHECK (State.NumberOfEntries == 6);

  for (Index = 0; Index < 3; ++Index) {
    CHECK (AcpiStateSwitch (&State, FALSE) == EFI_SUCCESS);
    CHECK (memcmp (&mFirmware, &mOriginal, sizeof (mFirmware)) == 0);
    CHECK (AcpiStateSwitch (&State, FALSE) == EFI_ALREADY_STARTED);
    CHECK (memcmp (&mFirmware, &mOriginal, sizeof (mFirmware)) == 0);

    CHECK (AcpiStateSwitch (&State, TRUE) == EFI_SUCCESS);
    CHECK (memcmp (&mFirmware, &mPatched, sizeof (mFirmware)) == 0);
    CHECK (AcpiStateSwitch (&State, TRUE) == EFI_ALREADY_STARTED);
    CHECK (memcmp (&mFirmware, &mPatched, sizeof (mFirmware)) == 0);
  }

  AcpiStateFree (&State);
  CHECK ((State.Entries == NULL) && (State.NumberOfEntries == 0));
}

STATIC
VOID
TestExternalChanges (
  VOID
  )
{
  OC_ACPI_STATE  State;

  PrepareState (&State);
  CHECK (AcpiStateSwitch (&State, FALSE) == EFI_SUCCESS);

  //
  // Firmware fields next to the hardware signature must never be touched.
  //
  mFirmware.Facs.FirmwareWakingVector = 0x9000;

  //
  // Firmware data changed before booting macOS must come back afterwards.
  //
  mFirmware.Dsdt[50] = 0x77;
  CHECK (AcpiStateSwitch (&State, TRUE) == EFI_SUCCESS);
  CHECK (mFirmware.Dsdt[100] == 4);
  CHECK (mFirmware.Facs.FirmwareWakingVector == 0x9000);
  CHECK (AcpiStateSwitch (&State, FALSE) == EFI_SUCCESS);
  CHECK (mFirmware.Dsdt[50] == 0x77);
  CHECK (mFirmware.Dsdt[100] == mOriginal.Dsdt[100]);
  CHECK (mFirmware.Facs.FirmwareWakingVector == 0x9000);
  CHECK (mFirmware.Facs.HardwareSignature == mOriginal.Facs.HardwareSignature);

  //
  // Table list published by the firmware meanwhile must not be overwritten.
  //
  CHECK (AcpiStateSwitch (&State, TRUE) == EFI_SUCCESS);
  mFirmware.Rsdp.XsdtAddress = 0x8000;
  CHECK (AcpiStateSwitch (&State, FALSE) == EFI_SUCCESS);
  CHECK (mFirmware.Rsdp.XsdtAddress == 0x8000);
  CHECK (mFirmware.Fadt.Flags == mOriginal.Fadt.Flags);

  AcpiStateFree (&State);
}

STATIC
VOID
TestLegacyTables (
  VOID
  )
{
  OC_ACPI_CONTEXT  Context;
  OC_ACPI_STATE    State;
  UINT32           Index;

  //
  // ACPI 1.0 has no RSDP length and no XSDT, FADT has no FACS fields here.
  //
  InitFirmware (&Context);
  mFirmware.Rsdp.Revision      = 0;
  mFirmware.Fadt.Header.Length = sizeof (EFI_ACPI_DESCRIPTION_HEADER);
  Context.Xsdt                 = NULL;

  CHECK (AcpiStateSave (&Context, &State) == EFI_SUCCESS);
  CHECK (State.Entries[0].Size == 20);
  for (Index = 0; Index < State.NumberOfEntries; ++Index) {
    CHECK (State.Entries[Index].Address != &mFirmware.Facs.HardwareSignature);
  }

  AcpiStateFree (&State);
}

int
ENTRY_POINT (
  VOID
  )
{
  TestRepeatedSwitch ();
  TestExternalChanges ();
  TestLegacyTables ();

  if (mFailures != 0) {
    printf ("%u checks failed\n", mFailures);
    return 1;
  }

  printf ("All ACPI state tests passed\n");
  return 0;
}
