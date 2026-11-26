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

#include <Uefi.h>

#include <Guid/MemoryAttributesTable.h>
#include <Library/BaseMemoryLib.h>
#include <Library/BaseOverflowLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/OcMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

EFI_STATUS
OcAllocatePagesFromTop (
  IN     EFI_MEMORY_TYPE         MemoryType,
  IN     UINTN                   Pages,
  IN OUT EFI_PHYSICAL_ADDRESS    *Memory,
  IN     EFI_GET_MEMORY_MAP      GetMemoryMap   OPTIONAL,
  IN     EFI_ALLOCATE_PAGES      AllocatePages  OPTIONAL,
  IN     CHECK_ALLOCATION_RANGE  CheckRange     OPTIONAL
  )
{
  EFI_STATUS             Status;
  UINTN                  MemoryMapSize;
  EFI_MEMORY_DESCRIPTOR  *MemoryMap;
  UINTN                  MapKey;
  UINTN                  DescriptorSize;
  UINT32                 DescriptorVersion;
  EFI_PHYSICAL_ADDRESS   Candidate;
  UINT64                 AvailablePages;
  UINTN                  NumEntries;
  UINTN                  Index;
  EFI_PHYSICAL_ADDRESS   Ceiling;
  EFI_PHYSICAL_ADDRESS   Best;
  BOOLEAN                Found;
  EFI_MEMORY_DESCRIPTOR  *Desc;

  if ((Pages == 0) || ((CheckRange != NULL) && (Pages > (MAX_UINTN >> EFI_PAGE_SHIFT)))) {
    return EFI_INVALID_PARAMETER;
  }

  Status = OcGetCurrentMemoryMapAlloc (
             &MemoryMapSize,
             &MemoryMap,
             &MapKey,
             &DescriptorSize,
             &DescriptorVersion,
             GetMemoryMap,
             NULL
             );

  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = EFI_NOT_FOUND;

  NumEntries = MemoryMapSize / DescriptorSize;
  Ceiling    = *Memory;
  for (;;) {
    Found = FALSE;
    Best  = 0;
    for (Index = 0; Index < NumEntries; ++Index) {
      Desc = NEXT_MEMORY_DESCRIPTOR (MemoryMap, Index * DescriptorSize);
      if ((Desc->Type != EfiConventionalMemory) || (Desc->PhysicalStart >= *Memory)) {
        continue;
      }

      AvailablePages = MIN (Desc->NumberOfPages, (*Memory - Desc->PhysicalStart) >> EFI_PAGE_SHIFT);
      if (Pages <= AvailablePages) {
        Candidate = Desc->PhysicalStart + EFI_PAGES_TO_SIZE (AvailablePages - Pages);
        if ((Candidate < Ceiling) && (!Found || (Candidate > Best))) {
          Best  = Candidate;
          Found = TRUE;
        }
      }
    }

    if (!Found) {
      break;
    }

    Ceiling   = Best;
    Candidate = Best;
    if ((CheckRange != NULL) && CheckRange (Candidate, EFI_PAGES_TO_SIZE (Pages))) {
      continue;
    }

    Status = (AllocatePages != NULL ? AllocatePages : gBS->AllocatePages)(
               AllocateAddress,
               MemoryType,
               Pages,
               &Candidate
               );
    if (!EFI_ERROR (Status)) {
      *Memory = Candidate;
      break;
    }

    if ((Status != EFI_NOT_FOUND) && (Status != EFI_OUT_OF_RESOURCES)) {
      break;
    }
  }

  FreePool (MemoryMap);

  return Status;
}

UINT64
OcCountRuntimePages (
  IN  UINTN                  MemoryMapSize,
  IN  EFI_MEMORY_DESCRIPTOR  *MemoryMap,
  IN  UINTN                  DescriptorSize,
  OUT UINTN                  *DescriptorCount OPTIONAL
  )
{
  UINTN                  DescNum;
  UINT64                 PageNum;
  UINTN                  NumEntries;
  UINTN                  Index;
  EFI_MEMORY_DESCRIPTOR  *Desc;

  DescNum    = 0;
  PageNum    = 0;
  NumEntries = MemoryMapSize / DescriptorSize;
  Desc       = MemoryMap;

  for (Index = 0; Index < NumEntries; ++Index) {
    if (  (Desc->Type != EfiReservedMemoryType)
       && ((Desc->Attribute & EFI_MEMORY_RUNTIME) != 0))
    {
      ++DescNum;
      PageNum += Desc->NumberOfPages;
    }

    Desc = NEXT_MEMORY_DESCRIPTOR (Desc, DescriptorSize);
  }

  if (DescriptorCount != NULL) {
    *DescriptorCount = DescNum;
  }

  return PageNum;
}

UINTN
OcCountFreePages (
  OUT UINTN  *LowerMemory  OPTIONAL
  )
{
  UINTN                  MemoryMapSize;
  UINTN                  DescriptorSize;
  EFI_MEMORY_DESCRIPTOR  *MemoryMap;
  EFI_MEMORY_DESCRIPTOR  *EntryWalker;
  UINTN                  FreePages;

  FreePages = 0;
  if (LowerMemory != NULL) {
    *LowerMemory = 0;
  }

  MemoryMap = OcGetCurrentMemoryMap (&MemoryMapSize, &DescriptorSize, NULL, NULL, NULL, FALSE);
  if (MemoryMap == NULL) {
    return 0;
  }

  for (
       EntryWalker = MemoryMap;
       (UINT8 *)EntryWalker < ((UINT8 *)MemoryMap + MemoryMapSize);
       EntryWalker = NEXT_MEMORY_DESCRIPTOR (EntryWalker, DescriptorSize))
  {
    if (EntryWalker->Type != EfiConventionalMemory) {
      continue;
    }

    //
    // This cannot overflow even on 32-bit systems unless they have > 16 TB of RAM,
    // just assert to ensure that we have valid MemoryMap.
    //
    ASSERT (EntryWalker->NumberOfPages <= MAX_UINTN);
    ASSERT (MAX_UINTN - EntryWalker->NumberOfPages >= FreePages);
    FreePages += (UINTN)EntryWalker->NumberOfPages;

    if ((LowerMemory == NULL) || (EntryWalker->PhysicalStart >= BASE_4GB)) {
      continue;
    }

    if (EntryWalker->PhysicalStart + EFI_PAGES_TO_SIZE (EntryWalker->NumberOfPages) > BASE_4GB) {
      *LowerMemory += (UINTN)EFI_SIZE_TO_PAGES (BASE_4GB - EntryWalker->PhysicalStart);
    } else {
      *LowerMemory += (UINTN)EntryWalker->NumberOfPages;
    }
  }

  FreePool (MemoryMap);

  return FreePages;
}
