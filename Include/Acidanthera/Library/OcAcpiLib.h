/** @file
  Copyright (C) 2016, The HermitCrabs Lab. All rights reserved.

  All rights reserved.

  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
**/

#ifndef OC_ACPI_LIB_H
#define OC_ACPI_LIB_H

#include <IndustryStandard/Acpi62.h>
#include <Protocol/SimpleFileSystem.h>

#define OC_ACPI_NAME_SIZE  4

//
// RSDP and XSDT table definitions not provided by EDK2 due to no
// flexible array support.
//

#pragma pack(push, 1)

typedef struct {
  EFI_ACPI_DESCRIPTION_HEADER    Header;
  UINT32                         Tables[];
} OC_ACPI_6_2_ROOT_SYSTEM_DESCRIPTION_TABLE;

typedef struct {
  EFI_ACPI_DESCRIPTION_HEADER    Header;
  UINT64                         Tables[];
} OC_ACPI_6_2_EXTENDED_SYSTEM_DESCRIPTION_TABLE;

#pragma pack(pop)

//
// Operation region structure.
//
typedef struct {
  //
  // Region address.
  //
  UINT32    Address;
  //
  // Region name, not guaranteed to be null-terminated.
  //
  CHAR8     Name[OC_ACPI_NAME_SIZE+1];
} OC_ACPI_REGION;

//
// Main ACPI context describing current tableset worked on.
//
typedef struct {
  //
  // Pointer to original RSDP table.
  //
  EFI_ACPI_6_2_ROOT_SYSTEM_DESCRIPTION_POINTER     *Rsdp;
  //
  // Pointer to active RSDT table.
  //
  OC_ACPI_6_2_ROOT_SYSTEM_DESCRIPTION_TABLE        *Rsdt;
  //
  // Pointer to active XSDT table.
  //
  OC_ACPI_6_2_EXTENDED_SYSTEM_DESCRIPTION_TABLE    *Xsdt;
  //
  // Pointer to active FADT table.
  //
  EFI_ACPI_6_2_FIXED_ACPI_DESCRIPTION_TABLE        *Fadt;
  //
  // Pointer to active DSDT table.
  //
  EFI_ACPI_DESCRIPTION_HEADER                      *Dsdt;
  //
  // Current list of tables allocated from heap.
  //
  EFI_ACPI_COMMON_HEADER                           **Tables;
  //
  // Number of tables.
  //
  UINT32                                           NumberOfTables;
  //
  // Number of allocated table slots.
  //
  UINT32                                           AllocatedTables;
  //
  // Detected operation regions if any.
  //
  OC_ACPI_REGION                                   *Regions;
  //
  // Number of regions.
  //
  UINT32                                           NumberOfRegions;
  //
  // Number of allocated region slots.
  //
  UINT32                                           AllocatedRegions;
} OC_ACPI_CONTEXT;

//
// ACPI patch structure.
//
typedef struct {
  //
  // Find bytes.
  //
  CONST UINT8    *Find;
  //
  // Replace bytes.
  //
  CONST UINT8    *Replace;
  //
  // Find mask or NULL.
  //
  CONST UINT8    *Mask;
  //
  // Replace mask or NULL.
  //
  CONST UINT8    *ReplaceMask;
  //
  // Fully qualified name with ACPI path (e.g. \_SB_.PCI0.GFX0).
  //
  CONST CHAR8    *Base;
  //
  // Number of Base entries to skip before using.
  //
  UINT32         BaseSkip;
  //
  // Patch size.
  //
  UINT32         Size;
  //
  // Replace count or 0 for all.
  //
  UINT32         Count;
  //
  // Skip count or 0 to start from 1 match.
  //
  UINT32         Skip;
  //
  // Limit replacement size to this value or 0, which assumes table size.
  //
  UINT32         Limit;
  //
  // ACPI Table signature or 0.
  //
  UINT32         TableSignature;
  //
  // ACPI Table length or 0.
  //
  UINT32         TableLength;
  //
  // ACPI Table Id or 0.
  //
  UINT64         OemTableId;
} OC_ACPI_PATCH;

//
// Firmware memory changed by ACPI modifications.
//
typedef struct {
  //
  // Memory address.
  //
  VOID      *Address;
  //
  // Memory size.
  //
  UINT32    Size;
  //
  // Table signature for logging.
  //
  UINT32    Signature;
  //
  // Contents provided by the firmware.
  //
  UINT8     *Original;
  //
  // Contents after ACPI modifications, NULL before AcpiStateCommit.
  //
  UINT8     *Patched;
} OC_ACPI_STATE_ENTRY;

//
// State permitting to switch between firmware and patched ACPI tables.
//
typedef struct {
  //
  // Pointer to original RSDP table.
  //
  VOID                   *Rsdp;
  //
  // List of tracked firmware memory.
  //
  OC_ACPI_STATE_ENTRY    *Entries;
  //
  // Number of entries.
  //
  UINT32                 NumberOfEntries;
  //
  // Number of allocated entry slots.
  //
  UINT32                 AllocatedEntries;
  //
  // Patched tables are currently visible.
  //
  BOOLEAN                IsPatched;
} OC_ACPI_STATE;

/**
  Find ACPI System Tables for later table configuration.

  @param[in,out] Context  ACPI library context.

  @return EFI_SUCCESS when Rsdp and Xsdt or Rsdt are found.
**/
EFI_STATUS
AcpiInitContext (
  IN OUT OC_ACPI_CONTEXT  *Context
  );

/**
  Free ACPI context dynamic resources.

  @param[in,out] Context  ACPI library context.
**/
VOID
AcpiFreeContext (
  IN OUT OC_ACPI_CONTEXT  *Context
  );

/**
  Apply ACPI context to this system.

  @param[in,out] Context  ACPI library context.
**/
EFI_STATUS
AcpiApplyContext (
  IN OUT OC_ACPI_CONTEXT  *Context
  );

/**
  Delete one ACPI table.

  @param[in,out] Context     ACPI library context.
  @param[in]     Signature   Table signature or 0.
  @param[in]     Length      Table length or 0.
  @param[in]     OemTableId  Table Id or 0.
  @param[in]     All         Delete all tables or first matched.
**/
EFI_STATUS
AcpiDeleteTable (
  IN OUT OC_ACPI_CONTEXT  *Context,
  IN     UINT32           Signature,
  IN     UINT32           Length,
  IN     UINT64           OemTableId,
  IN     BOOLEAN          All
  );

/**
  Install one ACPI table. For DSDT this performs table replacement.

  @param[in,out] Context     ACPI library context.
  @param[in]     Data        Table data.
  @param[in]     Length      Table length.
**/
EFI_STATUS
AcpiInsertTable (
  IN OUT OC_ACPI_CONTEXT  *Context,
  IN     CONST UINT8      *Data,
  IN     UINT32           Length
  );

/**
  Normalise ACPI headers to contain 7-bit ASCII.

  @param[in,out] Context     ACPI library context.
**/
VOID
AcpiNormalizeHeaders (
  IN OUT OC_ACPI_CONTEXT  *Context
  );

/**
  Patch ACPI tables.

  @param[in,out] Context     ACPI library context.
  @param[in]     Patch       ACPI patch.
**/
EFI_STATUS
AcpiApplyPatch (
  IN OUT OC_ACPI_CONTEXT  *Context,
  IN     OC_ACPI_PATCH    *Patch
  );

/**
  Try to load ACPI regions.

  @param[in,out] Context     ACPI library context.
**/
EFI_STATUS
AcpiLoadRegions (
  IN OUT OC_ACPI_CONTEXT  *Context
  );

/**
  Attempt to relocate ACPI regions based on loaded ones.

  @param[in,out] Context     ACPI library context.
**/
VOID
AcpiRelocateRegions (
  IN OUT OC_ACPI_CONTEXT  *Context
  );

/**
  Upgrade FADT to support reset register needed on very
  old legacy hardware.

  @param[in,out] Context     ACPI library context.

  @return EFI_SUCCESS if successful or not needed.
**/
EFI_STATUS
AcpiFadtEnableReset (
  IN OUT OC_ACPI_CONTEXT  *Context
  );

/**
  Reset BGRT Displayed status.

  @param[in,out] Context     ACPI library context.
**/
VOID
AcpiResetLogoStatus (
  IN OUT OC_ACPI_CONTEXT  *Context
  );

/**
  Sync ACPI table identifiers with SLIC.

  @param[in,out] Context     ACPI library context.
**/
VOID
AcpiSyncTableIds (
  IN OUT OC_ACPI_CONTEXT  *Context
  );

/**
  Log and reset FACS hardware signature.

  @param[in,out] Context     ACPI library context.
  @param[in]     Reset       Perform reset.
**/
VOID
AcpiHandleHardwareSignature (
  IN OUT OC_ACPI_CONTEXT  *Context,
  IN     BOOLEAN          Reset
  );

/**
  Save firmware ACPI tables prior to modifying them.
  Must be called right after AcpiInitContext.

  @param[in]  Context     ACPI library context.
  @param[out] State       ACPI state, valid on success only.

  @retval EFI_SUCCESS           State was saved.
  @retval EFI_OUT_OF_RESOURCES  Memory allocation failure.
**/
EFI_STATUS
AcpiStateSave (
  IN  OC_ACPI_CONTEXT  *Context,
  OUT OC_ACPI_STATE    *State
  );

/**
  Record ACPI modifications performed since AcpiStateSave.
  Must be called after AcpiApplyContext, patched tables remain visible.

  @param[in,out] State    ACPI state.

  @retval EFI_SUCCESS           Modifications were recorded, AcpiStateSwitch may be used.
  @retval EFI_OUT_OF_RESOURCES  Memory allocation failure, AcpiStateFree must be called.
**/
EFI_STATUS
AcpiStateCommit (
  IN OUT OC_ACPI_STATE  *State
  );

/**
  Make firmware or patched ACPI tables visible. Does not allocate memory.

  @param[in,out] State    ACPI state after AcpiStateCommit.
  @param[in]     Patched  TRUE for patched tables, FALSE for firmware tables.

  @retval EFI_SUCCESS          Requested tables are now visible.
  @retval EFI_ALREADY_STARTED  Requested tables were already visible.
  @retval EFI_WRITE_PROTECTED  Some of the memory could not be written.
**/
EFI_STATUS
AcpiStateSwitch (
  IN OUT OC_ACPI_STATE  *State,
  IN     BOOLEAN        Patched
  );

/**
  Free ACPI state. Currently visible tables are left unchanged.

  @param[in,out] State    ACPI state.
**/
VOID
AcpiStateFree (
  IN OUT OC_ACPI_STATE  *State
  );

/**
  Dump ACPI tables to the specified directory.

  @param[in] Root  Directory to write tables.
**/
EFI_STATUS
AcpiDumpTables (
  IN EFI_FILE_PROTOCOL  *Root
  );

/**
  Finds offset of required entry in ACPI table in case it exists.

  @param[in]  Table       Pointer to start of ACPI table.
  @param[in]  PathString  Path to entry which must be found.
  @param[in]  Entry       Number of entry which must be found.
  @param[out] Offset      Offset of the entry if it was found.
  @param[out] TableLength Length of ACPI table.

  @retval EFI_SUCCESS           Required entry was found.
  @retval EFI_NOT_FOUND         Required entry was not found.
  @retval EFI_DEVICE_ERROR      Error occured during parsing ACPI table.
  @retval EFI_OUT_OF_RESOURCES  Nesting limit has been reached.
  @retval EFI_INVALID_PARAMETER Got wrong path to the entry.
**/
EFI_STATUS
AcpiFindEntryInMemory (
  IN     UINT8        *Table,
  IN     CONST CHAR8  *PathString,
  IN     UINT8        Entry,
  OUT UINT32          *Offset,
  IN     UINT32       TableLength OPTIONAL
  );

#endif // OC_ACPI_LIB_H
