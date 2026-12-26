/** @file
  Switching between firmware and patched ACPI tables.

  Copyright (c) 2026, amane1234. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Uefi.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/OcAcpiLib.h>

#include <IndustryStandard/Acpi62.h>

//
// Firmware memory modified in place besides the listed tables:
// RSDP, RSDT, XSDT, DSDT, and FACS hardware signature.
//
#define ACPI_STATE_EXTRA_ENTRIES  5

/**
  Remember current contents of firmware memory.

  @param[in,out] State      ACPI state.
  @param[in]     Address    Memory address.
  @param[in]     Size       Memory size.
  @param[in]     Signature  Table signature for logging.

  @retval EFI_SUCCESS           Contents were saved or are already covered.
  @retval EFI_OUT_OF_RESOURCES  Memory allocation failure.
**/
STATIC
EFI_STATUS
AcpiStateAddEntry (
  IN OUT OC_ACPI_STATE  *State,
  IN     VOID           *Address,
  IN     UINT32         Size,
  IN     UINT32         Signature
  )
{
  OC_ACPI_STATE_ENTRY  *Entry;
  UINT32               Index;

  if ((Address == NULL) || (Size == 0)) {
    return EFI_SUCCESS;
  }

  //
  // The same table may be referenced more than once (e.g. multiple FADT entries).
  //
  for (Index = 0; Index < State->NumberOfEntries; ++Index) {
    if (State->Entries[Index].Address == Address) {
      return EFI_SUCCESS;
    }
  }

  ASSERT (State->NumberOfEntries < State->AllocatedEntries);

  Entry           = &State->Entries[State->NumberOfEntries];
  Entry->Original = AllocateCopyPool (Size, Address);
  if (Entry->Original == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Entry->Patched   = NULL;
  Entry->Address   = Address;
  Entry->Size      = Size;
  Entry->Signature = Signature;
  ++State->NumberOfEntries;

  return EFI_SUCCESS;
}

/**
  Obtain FACS hardware signature field.
  Other FACS fields belong to the firmware and must not be saved.

  @param[in] Fadt  FADT table.

  @return FACS hardware signature address or NULL.
**/
STATIC
UINT32 *
AcpiStateGetHardwareSignature (
  IN EFI_ACPI_6_2_FIXED_ACPI_DESCRIPTION_TABLE  *Fadt
  )
{
  EFI_ACPI_6_2_FIRMWARE_ACPI_CONTROL_STRUCTURE  *Facs;

  Facs = NULL;

  if (Fadt->Header.Length >= OFFSET_OF (EFI_ACPI_6_2_FIXED_ACPI_DESCRIPTION_TABLE, XFirmwareCtrl) + sizeof (Fadt->XFirmwareCtrl)) {
    Facs = (EFI_ACPI_6_2_FIRMWARE_ACPI_CONTROL_STRUCTURE *)(UINTN)Fadt->XFirmwareCtrl;
  }

  if (  (Facs == NULL)
     && (Fadt->Header.Length >= OFFSET_OF (EFI_ACPI_6_2_FIXED_ACPI_DESCRIPTION_TABLE, FirmwareCtrl) + sizeof (Fadt->FirmwareCtrl)))
  {
    Facs = (EFI_ACPI_6_2_FIRMWARE_ACPI_CONTROL_STRUCTURE *)(UINTN)Fadt->FirmwareCtrl;
  }

  if (  (Facs == NULL)
     || (Facs->Length < OFFSET_OF (EFI_ACPI_6_2_FIRMWARE_ACPI_CONTROL_STRUCTURE, HardwareSignature) + sizeof (Facs->HardwareSignature)))
  {
    return NULL;
  }

  return &Facs->HardwareSignature;
}

EFI_STATUS
AcpiStateSave (
  IN  OC_ACPI_CONTEXT  *Context,
  OUT OC_ACPI_STATE    *State
  )
{
  EFI_STATUS  Status;
  UINT32      Index;
  UINT32      RsdpSize;

  ZeroMem (State, sizeof (*State));

  State->AllocatedEntries = Context->NumberOfTables + ACPI_STATE_EXTRA_ENTRIES;
  State->Entries          = AllocateZeroPool (State->AllocatedEntries * sizeof (State->Entries[0]));
  if (State->Entries == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  State->Rsdp = Context->Rsdp;

  //
  // ACPI 1.0 RSDP has no Length field and only includes the first 20 bytes.
  //
  if (Context->Rsdp->Revision == 0) {
    RsdpSize = OFFSET_OF (EFI_ACPI_6_2_ROOT_SYSTEM_DESCRIPTION_POINTER, Length);
  } else {
    RsdpSize = Context->Rsdp->Length;
  }

  Status = AcpiStateAddEntry (State, Context->Rsdp, RsdpSize, SIGNATURE_32 ('R', 'S', 'D', 'P'));

  if (!EFI_ERROR (Status) && (Context->Rsdt != NULL)) {
    Status = AcpiStateAddEntry (State, Context->Rsdt, Context->Rsdt->Header.Length, Context->Rsdt->Header.Signature);
  }

  if (!EFI_ERROR (Status) && (Context->Xsdt != NULL)) {
    Status = AcpiStateAddEntry (State, Context->Xsdt, Context->Xsdt->Header.Length, Context->Xsdt->Header.Signature);
  }

  if (!EFI_ERROR (Status) && (Context->Dsdt != NULL)) {
    Status = AcpiStateAddEntry (State, Context->Dsdt, Context->Dsdt->Length, Context->Dsdt->Signature);
  }

  if (!EFI_ERROR (Status) && (Context->Fadt != NULL)) {
    Status = AcpiStateAddEntry (
               State,
               AcpiStateGetHardwareSignature (Context->Fadt),
               sizeof (UINT32),
               EFI_ACPI_6_2_FIRMWARE_ACPI_CONTROL_STRUCTURE_SIGNATURE
               );
  }

  for (Index = 0; !EFI_ERROR (Status) && Index < Context->NumberOfTables; ++Index) {
    Status = AcpiStateAddEntry (
               State,
               Context->Tables[Index],
               Context->Tables[Index]->Length,
               Context->Tables[Index]->Signature
               );
  }

  if (EFI_ERROR (Status)) {
    AcpiStateFree (State);
  }

  return Status;
}

EFI_STATUS
AcpiStateCommit (
  IN OUT OC_ACPI_STATE  *State
  )
{
  OC_ACPI_STATE_ENTRY  *Entry;
  UINT32               Index;
  UINT32               DstIndex;

  //
  // Tables created by OpenCore are only reachable through the changed firmware
  // memory, so it is enough to track the latter. The new tables stay allocated.
  //
  for (Index = 0; Index < State->NumberOfEntries; ++Index) {
    Entry = &State->Entries[Index];
    if (CompareMem (Entry->Address, Entry->Original, Entry->Size) != 0) {
      Entry->Patched = AllocateCopyPool (Entry->Size, Entry->Address);
      if (Entry->Patched == NULL) {
        return EFI_OUT_OF_RESOURCES;
      }
    }
  }

  for (DstIndex = 0, Index = 0; Index < State->NumberOfEntries; ++Index) {
    Entry = &State->Entries[Index];
    if (Entry->Patched == NULL) {
      FreePool (Entry->Original);
      continue;
    }

    DEBUG ((
      DEBUG_INFO,
      "OCA: Tracking %.4a change at %p of %u bytes\n",
      (CHAR8 *)&Entry->Signature,
      Entry->Address,
      Entry->Size
      ));

    CopyMem (&State->Entries[DstIndex], Entry, sizeof (*Entry));
    ++DstIndex;
  }

  State->NumberOfEntries = DstIndex;
  State->IsPatched       = TRUE;

  return EFI_SUCCESS;
}

EFI_STATUS
AcpiStateSwitch (
  IN OUT OC_ACPI_STATE  *State,
  IN     BOOLEAN        Patched
  )
{
  EFI_STATUS           Status;
  OC_ACPI_STATE_ENTRY  *Entry;
  UINT32               Index;
  UINT8                *Expected;
  UINT8                *Target;

  if (State->IsPatched == Patched) {
    return EFI_ALREADY_STARTED;
  }

  Status = EFI_SUCCESS;

  for (Index = 0; Index < State->NumberOfEntries; ++Index) {
    Entry    = &State->Entries[Index];
    Expected = Patched ? Entry->Original : Entry->Patched;
    Target   = Patched ? Entry->Patched : Entry->Original;

    if (CompareMem (Entry->Address, Expected, Entry->Size) != 0) {
      DEBUG ((
        DEBUG_WARN,
        "OCA: %.4a at %p was changed externally before switching to %a\n",
        (CHAR8 *)&Entry->Signature,
        Entry->Address,
        Patched ? "patched" : "original"
        ));

      if (Patched) {
        //
        // Return to the most recent firmware data later on.
        //
        CopyMem (Entry->Original, Entry->Address, Entry->Size);
      } else if (Entry->Address == (VOID *)State->Rsdp) {
        //
        // Firmware published its own table list, older pointers may be stale.
        //
        continue;
      }
    }

    CopyMem (Entry->Address, Target, Entry->Size);

    if (CompareMem (Entry->Address, Target, Entry->Size) != 0) {
      DEBUG ((
        DEBUG_ERROR,
        "OCA: Failed to write %a %.4a at %p\n",
        Patched ? "patched" : "original",
        (CHAR8 *)&Entry->Signature,
        Entry->Address
        ));
      Status = EFI_WRITE_PROTECTED;
    }
  }

  State->IsPatched = Patched;

  return Status;
}

VOID
AcpiStateFree (
  IN OUT OC_ACPI_STATE  *State
  )
{
  UINT32  Index;

  if (State->Entries != NULL) {
    for (Index = 0; Index < State->NumberOfEntries; ++Index) {
      FreePool (State->Entries[Index].Original);
      if (State->Entries[Index].Patched != NULL) {
        FreePool (State->Entries[Index].Patched);
      }
    }

    FreePool (State->Entries);
  }

  ZeroMem (State, sizeof (*State));
}
