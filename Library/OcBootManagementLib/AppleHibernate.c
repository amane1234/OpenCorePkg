/** @file
  Copyright (C) 2019, vit9696. All rights reserved.

  All rights reserved.

  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
**/

#include <Guid/AppleVariable.h>

#include <IndustryStandard/AppleHibernate.h>

#include <Library/MemoryAllocationLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/OcBootManagementLib.h>
#include <Library/OcCryptoLib.h>
#include <Library/OcDevicePathLib.h>
#include <Library/OcDebugLogLib.h>
#include <Library/OcRtcLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

STATIC BOOLEAN  mHibernatePairInvalid;

typedef struct {
  CHAR16    *Name;
  VOID      *Data;
  UINTN     Size;
  UINT32    Attributes;
} HIBERNATE_VARIABLE;

STATIC
EFI_STATUS
InternalVerifyVariable (
  IN HIBERNATE_VARIABLE  *Expected
  )
{
  EFI_STATUS  Status;
  VOID        *Data;
  UINTN       Size;
  UINT32      Attributes;

  Data   = NULL;
  Status = GetVariable3 (Expected->Name, &gAppleBootVariableGuid, &Data, &Size, &Attributes);
  if (Status == EFI_NOT_FOUND) {
    return Expected->Size == 0 ? EFI_SUCCESS : EFI_DEVICE_ERROR;
  }

  if (!EFI_ERROR (Status)) {
    if ((Expected->Size == 0) || (Size != Expected->Size) || (Attributes != Expected->Attributes) ||
        (CompareMem (Data, Expected->Data, Size) != 0))
    {
      Status = EFI_DEVICE_ERROR;
    }

    if (Data != NULL) {
      SecureZeroMem (Data, Size);
      FreePool (Data);
    }
  }

  return Status;
}

STATIC
EFI_STATUS
InternalWriteVariable (
  IN HIBERNATE_VARIABLE  *Variable
  )
{
  EFI_STATUS  Status;

  Status = gRT->SetVariable (
                  Variable->Name,
                  &gAppleBootVariableGuid,
                  Variable->Attributes,
                  Variable->Size,
                  Variable->Data
                  );
  if ((Variable->Size == 0) && (Status == EFI_NOT_FOUND)) {
    Status = EFI_SUCCESS;
  }

  return EFI_ERROR (Status) ? Status : InternalVerifyVariable (Variable);
}

STATIC
EFI_STATUS
InternalPublishHibernateVars (
  IN AppleRTCHibernateVars  *RtcVars
  )
{
  HIBERNATE_VARIABLE  New[2];
  HIBERNATE_VARIABLE  Old[ARRAY_SIZE (New)];
  EFI_STATUS          Status;
  EFI_STATUS          RestoreStatus;
  UINTN               Index;
  UINTN               Attempted;

  New[0].Name       = L"boot-image-key";
  New[0].Data       = RtcVars->wiredCryptKey;
  New[0].Size       = sizeof (RtcVars->wiredCryptKey);
  New[0].Attributes = EFI_VARIABLE_BOOTSERVICE_ACCESS;
  New[1].Name       = L"boot-signature";
  New[1].Data       = RtcVars->booterSignature;
  New[1].Size       = sizeof (RtcVars->booterSignature);
  New[1].Attributes = EFI_VARIABLE_BOOTSERVICE_ACCESS;

  Attempted = 0;
  ZeroMem (Old, sizeof (Old));
  for (Index = 0; Index < ARRAY_SIZE (New); ++Index) {
    Old[Index].Name = New[Index].Name;
    Status          = GetVariable3 (Old[Index].Name, &gAppleBootVariableGuid, &Old[Index].Data, &Old[Index].Size, &Old[Index].Attributes);
    if (Status == EFI_NOT_FOUND) {
      Old[Index].Size       = 0;
      Old[Index].Attributes = 0;
    } else if (EFI_ERROR (Status)) {
      goto Done;
    }
  }

  for (Index = 0; Index < ARRAY_SIZE (New); ++Index) {
    ++Attempted;
    Status = InternalWriteVariable (&New[Index]);
    if (EFI_ERROR (Status)) {
      break;
    }
  }

  if (!EFI_ERROR (Status)) {
    // Recheck the first value after publishing the second.
    Status = InternalVerifyVariable (&New[0]);
  }

  if (!EFI_ERROR (Status)) {
    mHibernatePairInvalid = FALSE;
  } else {
    while (Attempted > 0) {
      --Attempted;
      if (EFI_ERROR (InternalVerifyVariable (&Old[Attempted]))) {
        RestoreStatus = InternalWriteVariable (&Old[Attempted]);
        if (EFI_ERROR (RestoreStatus)) {
          mHibernatePairInvalid = TRUE;
          DEBUG ((DEBUG_ERROR, "OCB: Hibernate rollback of %s failed - %r\n", Old[Attempted].Name, RestoreStatus));
          Status = RestoreStatus;
        }
      }
    }

    if (mHibernatePairInvalid) {
      // Also invalidate the firmware-visible commit marker for independent consumers.
      RestoreStatus = gRT->SetVariable (L"boot-signature", &gAppleBootVariableGuid, 0, 0, NULL);
      if (EFI_ERROR (RestoreStatus) && (RestoreStatus != EFI_NOT_FOUND)) {
        DEBUG ((DEBUG_ERROR, "OCB: Cannot invalidate wake signature - %r\n", RestoreStatus));
      }
    }
  }

Done:
  for (Index = 0; Index < ARRAY_SIZE (Old); ++Index) {
    if (Old[Index].Data != NULL) {
      SecureZeroMem (Old[Index].Data, Old[Index].Size);
      FreePool (Old[Index].Data);
    }
  }

  return Status;
}

EFI_STATUS
OcActivateHibernateWake (
  IN UINT32  HibernateMask
  )
{
  EFI_STATUS                Status;
  UINTN                     Size;
  UINT32                    Attributes;
  VOID                      *Value;
  AppleRTCHibernateVars     RtcVars;
  BOOLEAN                   HasHibernateInfo;
  BOOLEAN                   HasHibernateInfoInRTC;
  BOOLEAN                   HasNvramSource;
  UINT8                     Index;
  UINT8                     *RtcRawVars;
  EFI_DEVICE_PATH_PROTOCOL  *BootImagePath;
  EFI_DEVICE_PATH_PROTOCOL  *RemainingPath;
  INTN                      NumPatchedNodes;
  HIBERNATE_VARIABLE        BootImage;

  if (HibernateMask == HIBERNATE_MODE_NONE) {
    return EFI_INVALID_PARAMETER;
  }

  HasNvramSource        = FALSE;
  HasHibernateInfo      = FALSE;
  HasHibernateInfoInRTC = FALSE;

  //
  // If legacy boot-switch-vars exists (NVRAM working), then use it.
  //
  Status = GetVariable2 (L"boot-switch-vars", &gAppleBootVariableGuid, &Value, &Size);
  if (!EFI_ERROR (Status)) {
    //
    // Leave it as is.
    //
    SecureZeroMem (Value, Size);
    FreePool (Value);
    DEBUG ((DEBUG_INFO, "OCB: Found legacy boot-switch-vars\n"));
    return EFI_SUCCESS;
  }

  //
  // A failing boot-switch-vars read is no reason to stop: the RTC path exists for broken NVRAM.
  //
  if (Status != EFI_NOT_FOUND) {
    DEBUG ((DEBUG_INFO, "OCB: Ignoring unreadable boot-switch-vars - %r\n", Status));
  }

  Status = GetVariable3 (
             L"boot-image",
             &gAppleBootVariableGuid,
             (VOID **)&BootImagePath,
             &Size,
             &Attributes
             );
  if (!EFI_ERROR (Status)) {
    if (IsDevicePathValid (BootImagePath, Size)) {
      DebugPrintDevicePath (
        DEBUG_INFO,
        "OCB: boot-image pre-fix",
        BootImagePath
        );

      //
      // WARN: BootImagePath must be allocated from pool as it may be reallocated.
      //
      NumPatchedNodes = OcFixAppleBootDevicePath (
                          &BootImagePath,
                          &RemainingPath
                          );
      Size = GetDevicePathSize (BootImagePath);
      if (NumPatchedNodes > 0) {
        DebugPrintDevicePath (
          DEBUG_INFO,
          "OCB: boot-image post-fix",
          BootImagePath
          );

        BootImage.Name       = L"boot-image";
        BootImage.Attributes = Attributes;
        BootImage.Size       = Size;
        BootImage.Data       = BootImagePath;
        Status               = InternalWriteVariable (&BootImage);
      }

      if (NumPatchedNodes >= 0) {
        DebugPrintDevicePath (
          DEBUG_INFO,
          "OCB: boot-image post-fix remainder",
          RemainingPath
          );
      }
    } else {
      DEBUG ((DEBUG_INFO, "OCB: Invalid boot-image variable\n"));
    }

    SecureZeroMem (BootImagePath, Size);
    FreePool (BootImagePath);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  DEBUG ((DEBUG_INFO, "OCB: boot-image is %u bytes - %r\n", (UINT32)Size, Status));

  RtcRawVars = (UINT8 *)&RtcVars;

  //
  // Work with RTC memory if allowed.
  //
  if (HibernateMask & HIBERNATE_MODE_RTC) {
    for (Index = 0; Index < sizeof (AppleRTCHibernateVars); Index++) {
      RtcRawVars[Index] = OcRtcRead (Index + 128);
    }

    HasHibernateInfoInRTC = RtcVars.signature[0] == 'A'
                            && RtcVars.signature[1] == 'A'
                            && RtcVars.signature[2] == 'P'
                            && RtcVars.signature[3] == 'L';
    HasHibernateInfo = HasHibernateInfoInRTC;

    DEBUG ((DEBUG_INFO, "OCB: RTC hibernation is %d\n", HasHibernateInfoInRTC));
  }

  if (HibernateMask & HIBERNATE_MODE_NVRAM) {
    //
    // If RTC variables is still written to NVRAM (and RTC is broken).
    // Prior to 10.13.6.
    //
    Status = GetVariable2 (L"IOHibernateRTCVariables", &gAppleBootVariableGuid, &Value, &Size);
    if (!HasHibernateInfo && !EFI_ERROR (Status) && (Size == sizeof (RtcVars))) {
      CopyMem (RtcRawVars, Value, sizeof (RtcVars));
      HasHibernateInfo = RtcVars.signature[0] == 'A'
                         && RtcVars.signature[1] == 'A'
                         && RtcVars.signature[2] == 'P'
                         && RtcVars.signature[3] == 'L';
    }

    DEBUG ((
      DEBUG_INFO,
      "OCB: NVRAM hibernation is %d / %r / %u\n",
      HasHibernateInfo,
      Status,
      (UINT32)Size
      ));

    if (!EFI_ERROR (Status)) {
      HasNvramSource = TRUE;
      SecureZeroMem (Value, Size);
      FreePool (Value);
    } else if ((Status != EFI_NOT_FOUND) && !HasHibernateInfo) {
      SecureZeroMem (&RtcVars, sizeof (RtcVars));
      return Status;
    }
  }

  Status = EFI_NOT_FOUND;
  if (HasHibernateInfo) {
    Status = InternalPublishHibernateVars (&RtcVars);
    if (!EFI_ERROR (Status) && HasNvramSource) {
      Status = gRT->SetVariable (L"IOHibernateRTCVariables", &gAppleBootVariableGuid, 0, 0, NULL);
    }
  }

  //
  // Erase RTC memory similarly to AppleBds.
  //
  if (!EFI_ERROR (Status) && HasHibernateInfoInRTC) {
    SecureZeroMem (RtcRawVars, sizeof (AppleRTCHibernateVars));
    RtcVars.signature[0] = 'D';
    RtcVars.signature[1] = 'E';
    RtcVars.signature[2] = 'A';
    RtcVars.signature[3] = 'D';

    for (Index = 0; Index < sizeof (AppleRTCHibernateVars); Index++) {
      OcRtcWrite (Index + 128, RtcRawVars[Index]);
    }
  }

  SecureZeroMem (&RtcVars, sizeof (RtcVars));
  return Status;
}

BOOLEAN
OcIsAppleHibernateWake (
  VOID
  )
{
  EFI_STATUS  Status;
  UINTN       ValueSize;

  //
  // This is reverse engineered from boot.efi.
  // To cancel hibernate wake it is enough to delete the variables.
  // Starting with 10.13.6 boot-switch-vars is no longer supported.
  //
  ValueSize = 0;
  Status    = gRT->GetVariable (
                     L"boot-signature",
                     &gAppleBootVariableGuid,
                     NULL,
                     &ValueSize,
                     NULL
                     );

  if (!mHibernatePairInvalid && (Status == EFI_BUFFER_TOO_SMALL) &&
      (ValueSize == sizeof (((AppleRTCHibernateVars *)0)->booterSignature)))
  {
    ValueSize = 0;
    Status    = gRT->GetVariable (
                       L"boot-image-key",
                       &gAppleBootVariableGuid,
                       NULL,
                       &ValueSize,
                       NULL
                       );

    if ((Status == EFI_BUFFER_TOO_SMALL) && (ValueSize == sizeof (((AppleRTCHibernateVars *)0)->wiredCryptKey))) {
      return TRUE;
    }
  }

  ValueSize = 0;
  Status    = gRT->GetVariable (
                     L"boot-switch-vars",
                     &gAppleBootVariableGuid,
                     NULL,
                     &ValueSize,
                     NULL
                     );

  if (Status == EFI_BUFFER_TOO_SMALL) {
    return TRUE;
  }

  return FALSE;
}
