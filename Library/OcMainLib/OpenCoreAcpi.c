/** @file
  OpenCore driver.

Copyright (c) 2019, vit9696. All rights reserved.<BR>
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

**/

#include <Library/OcMainLib.h>

#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/OcAcpiLib.h>
#include <Library/OcDebugLogLib.h>
#include <Library/OcFileLib.h>
#include <Library/OcMiscLib.h>
#include <Library/OcStringLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>

//
// ACPI state used by AppleOnly quirk.
//
STATIC OC_ACPI_STATE  mAcpiState;
STATIC BOOLEAN        mAcpiStateReady;

STATIC
VOID
OcAcpiAddTables (
  IN OC_GLOBAL_CONFIG    *Config,
  IN OC_STORAGE_CONTEXT  *Storage,
  IN OC_ACPI_CONTEXT     *Context
  )
{
  EFI_STATUS         Status;
  UINT8              *TableData;
  UINT32             TableDataLength;
  UINT32             Index;
  OC_ACPI_ADD_ENTRY  *Table;
  CONST CHAR8        *TablePath;
  CHAR16             FullPath[OC_STORAGE_SAFE_PATH_MAX];

  for (Index = 0; Index < Config->Acpi.Add.Count; ++Index) {
    Table     = Config->Acpi.Add.Values[Index];
    TablePath = OC_BLOB_GET (&Table->Path);

    if (!Table->Enabled || (TablePath[0] == '\0')) {
      DEBUG ((DEBUG_INFO, "OC: Skipping add ACPI %a (%d)\n", TablePath, Table->Enabled));
      continue;
    }

    Status = OcUnicodeSafeSPrint (FullPath, sizeof (FullPath), OPEN_CORE_ACPI_PATH "%a", TablePath);
    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_WARN,
        "OC: Failed to fit ACPI path %s%a",
        OPEN_CORE_ACPI_PATH,
        TablePath
        ));
      continue;
    }

    UnicodeUefiSlashes (FullPath);

    TableData = OcStorageReadFileUnicode (Storage, FullPath, &TableDataLength);

    if (TableData == NULL) {
      DEBUG ((
        DEBUG_WARN,
        "OC: Failed to find ACPI %a\n",
        TablePath
        ));
      continue;
    }

    Status = AcpiInsertTable (Context, TableData, TableDataLength);

    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_WARN,
        "OC: Failed to add ACPI %a - %r\n",
        TablePath,
        Status
        ));
    }
  }
}

STATIC
VOID
OcAcpiDeleteTables (
  IN OC_GLOBAL_CONFIG  *Config,
  IN OC_ACPI_CONTEXT   *Context
  )
{
  EFI_STATUS            Status;
  UINT32                Index;
  UINT32                Signature;
  UINT64                OemTableId;
  OC_ACPI_DELETE_ENTRY  *Table;

  for (Index = 0; Index < Config->Acpi.Delete.Count; ++Index) {
    Table = Config->Acpi.Delete.Values[Index];

    if (!Table->Enabled) {
      continue;
    }

    CopyMem (&Signature, Table->TableSignature, sizeof (Table->TableSignature));
    CopyMem (&OemTableId, Table->OemTableId, sizeof (Table->OemTableId));

    Status = AcpiDeleteTable (
               Context,
               Signature,
               Table->TableLength,
               OemTableId,
               Table->All
               );

    if (EFI_ERROR (Status)) {
      DEBUG ((
        DEBUG_WARN,
        "OC: Failed to drop ACPI %08X %016LX %u (%d) - %r\n",
        Signature,
        OemTableId,
        Table->TableLength,
        Table->All,
        Status
        ));
    }
  }
}

STATIC
VOID
OcAcpiPatchTables (
  IN OC_GLOBAL_CONFIG  *Config,
  IN OC_ACPI_CONTEXT   *Context
  )
{
  EFI_STATUS           Status;
  UINT32               Index;
  OC_ACPI_PATCH_ENTRY  *UserPatch;
  CONST CHAR8          *Comment;
  OC_ACPI_PATCH        Patch;

  for (Index = 0; Index < Config->Acpi.Patch.Count; ++Index) {
    UserPatch = Config->Acpi.Patch.Values[Index];

    if (!UserPatch->Enabled) {
      continue;
    }

    Comment = OC_BLOB_GET (&UserPatch->Comment);

    //
    // Ignore patch if:
    // - There is nothing to replace.
    // - Find and replace mismatch in size.
    // - Mask and ReplaceMask mismatch in size when are available.
    //
    if (  (UserPatch->Replace.Size == 0)
       || ((UserPatch->Find.Size > 0) && (UserPatch->Find.Size != UserPatch->Replace.Size))
       || ((UserPatch->Find.Size == 0) && (OC_BLOB_GET (&UserPatch->Base)[0] == '\0'))
       || ((UserPatch->Mask.Size > 0) && (UserPatch->Find.Size != UserPatch->Mask.Size))
       || ((UserPatch->ReplaceMask.Size > 0) && (UserPatch->Replace.Size != UserPatch->ReplaceMask.Size)))
    {
      DEBUG ((DEBUG_ERROR, "OC: ACPI patch (%a) at %u is borked\n", Comment, Index));
      continue;
    }

    ZeroMem (&Patch, sizeof (Patch));

    Patch.Find    = OC_BLOB_GET (&UserPatch->Find);
    Patch.Replace = OC_BLOB_GET (&UserPatch->Replace);

    if (UserPatch->Mask.Size > 0) {
      Patch.Mask = OC_BLOB_GET (&UserPatch->Mask);
    }

    if (UserPatch->ReplaceMask.Size > 0) {
      Patch.ReplaceMask = OC_BLOB_GET (&UserPatch->ReplaceMask);
    }

    Patch.Base     = OC_BLOB_GET (&UserPatch->Base);
    Patch.BaseSkip = UserPatch->BaseSkip;
    Patch.Size     = UserPatch->Replace.Size;
    Patch.Count    = UserPatch->Count;
    Patch.Skip     = UserPatch->Skip;
    Patch.Limit    = UserPatch->Limit;
    CopyMem (&Patch.TableSignature, UserPatch->TableSignature, sizeof (UserPatch->TableSignature));
    Patch.TableLength = UserPatch->TableLength;
    CopyMem (&Patch.OemTableId, UserPatch->OemTableId, sizeof (UserPatch->OemTableId));

    DEBUG ((
      DEBUG_INFO,
      "OC: Applying %u byte ACPI patch (%a) at %u, skip %u, count %u\n",
      Patch.Size,
      Comment,
      Index,
      Patch.Skip,
      Patch.Count
      ));

    Status = AcpiApplyPatch (Context, &Patch);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_WARN, "OC: ACPI patcher failed (%a) at %u - %r\n", Comment, Index, Status));
    }
  }
}

/**
  Return to firmware ACPI tables after preparing the patched ones.
  On failure patched tables stay visible to every operating system,
  as macOS may not boot without them.
**/
STATIC
VOID
OcAcpiHidePatchedTables (
  VOID
  )
{
  EFI_STATUS  Status;

  Status = AcpiStateCommit (&mAcpiState);
  if (!EFI_ERROR (Status)) {
    Status = AcpiStateSwitch (&mAcpiState, FALSE);
    if (EFI_ERROR (Status)) {
      AcpiStateSwitch (&mAcpiState, TRUE);
    }
  }

  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "OC: Cannot hide patched ACPI, patching for every OS - %r\n", Status));
    AcpiStateFree (&mAcpiState);
    return;
  }

  mAcpiStateReady = TRUE;
  DEBUG ((DEBUG_INFO, "OC: Patched ACPI is ready, reserved for Apple booter\n"));
}

VOID
OcLoadAcpiSupport (
  IN OC_STORAGE_CONTEXT  *Storage,
  IN OC_GLOBAL_CONFIG    *Config
  )
{
  EFI_STATUS       Status;
  OC_ACPI_CONTEXT  Context;
  BOOLEAN          AppleOnly;

  Status = AcpiInitContext (&Context);

  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "OC: Failed to initialize ACPI support - %r\n", Status));
    return;
  }

  AppleOnly = Config->Acpi.Quirks.AppleOnly;
  if (AppleOnly) {
    Status = AcpiStateSave (&Context, &mAcpiState);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_WARN, "OC: Cannot save ACPI state, patching for every OS - %r\n", Status));
      AppleOnly = FALSE;
    }
  }

  OcAcpiDeleteTables (Config, &Context);

  if (Config->Acpi.Quirks.RebaseRegions) {
    AcpiLoadRegions (&Context);
  }

  if (Config->Acpi.Quirks.FadtEnableReset) {
    AcpiFadtEnableReset (&Context);
  }

  if (Config->Acpi.Quirks.ResetLogoStatus) {
    AcpiResetLogoStatus (&Context);
  }

  //
  // Log hardware signature.
  //
  AcpiHandleHardwareSignature (&Context, Config->Acpi.Quirks.ResetHwSig);

  if (Config->Acpi.Quirks.NormalizeHeaders) {
    AcpiNormalizeHeaders (&Context);
  }

  OcAcpiPatchTables (Config, &Context);

  OcAcpiAddTables (Config, Storage, &Context);

  if (Config->Acpi.Quirks.RebaseRegions) {
    AcpiRelocateRegions (&Context);
  }

  if (Config->Acpi.Quirks.SyncTableIds) {
    AcpiSyncTableIds (&Context);
  }

  AcpiApplyContext (&Context);

  AcpiFreeContext (&Context);

  if (AppleOnly) {
    OcAcpiHidePatchedTables ();
  }
}

VOID
OcAcpiImageStartHandler (
  IN OC_IMAGE_START_EVENT       Event,
  IN EFI_LOADED_IMAGE_PROTOCOL  *LoadedImage  OPTIONAL
  )
{
  EFI_STATUS  Status;

  if (!mAcpiStateReady) {
    return;
  }

  switch (Event) {
    case OcImageStartApple:
      Status = AcpiStateSwitch (&mAcpiState, TRUE);
      DEBUG ((
        EFI_ERROR (Status) ? DEBUG_ERROR : DEBUG_INFO,
        "OC: Using patched ACPI for Apple booter - %r\n",
        Status
        ));
      if (LoadedImage != NULL) {
        DebugPrintDevicePath (DEBUG_INFO, "OC: Apple booter path", LoadedImage->FilePath);
      }

      break;

    case OcImageReturnApple:
      Status = AcpiStateSwitch (&mAcpiState, FALSE);
      DEBUG ((
        EFI_ERROR (Status) ? DEBUG_ERROR : DEBUG_INFO,
        "OC: Apple booter returned, using firmware ACPI - %r\n",
        Status
        ));
      break;

    default:
      DEBUG ((DEBUG_INFO, "OC: Using %a ACPI for non-Apple image\n", mAcpiState.IsPatched ? "patched" : "firmware"));
      break;
  }
}

VOID
OcAcpiLoadPatchedReport (
  IN OC_GLOBAL_CONFIG  *Config,
  IN EFI_HANDLE        LoadHandle  OPTIONAL
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL  *Report;

  if ((LoadHandle == NULL) || !Config->Misc.Debug.SysReport) {
    return;
  }

  //
  // Use the same volume as the main report.
  //
  Fs = OcLocateRootVolume (LoadHandle, NULL);
  if (Fs == NULL) {
    Status = OcFindWritableFileSystem (&Fs);
    if (EFI_ERROR (Status)) {
      return;
    }
  }

  Status = OcSafeFileOpen (
             Fs,
             &Report,
             L"SysReport\\ACPIPatched",
             EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
             EFI_FILE_DIRECTORY
             );
  if (!EFI_ERROR (Status)) {
    DEBUG ((DEBUG_INFO, "OC: Patched ACPI report is already created, skipping\n"));
    Report->Close (Report);
    Fs->Close (Fs);
    return;
  }

  Status = OcSafeFileOpen (
             Fs,
             &Report,
             L"SysReport\\ACPIPatched",
             EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
             EFI_FILE_DIRECTORY
             );
  if (!EFI_ERROR (Status)) {
    if (mAcpiStateReady) {
      AcpiStateSwitch (&mAcpiState, TRUE);
    }

    Status = AcpiDumpTables (Report);

    if (mAcpiStateReady) {
      AcpiStateSwitch (&mAcpiState, FALSE);
    }

    Report->Close (Report);
  }

  DEBUG ((DEBUG_INFO, "OC: Patched ACPI dumping - %r\n", Status));

  Fs->Close (Fs);
}
