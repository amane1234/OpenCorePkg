/** @file
  Copyright (C) 2017, vit9696. All rights reserved.

  All rights reserved.

  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
**/

#include <AppleMacEfi.h>

#include <Guid/AppleVariable.h>

#include <Protocol/DevicePath.h>
#include <Protocol/DevicePathPropertyDatabase.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/BaseOverflowLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/OcMiscLib.h>

#define DEVICE_PATH_PROPERTY_DATA_SIGNATURE  \
  SIGNATURE_32 ('D', 'p', 'p', 'P')

// PROPERTY_DATABASE_FROM_PROTOCOL
#define PROPERTY_DATABASE_FROM_PROTOCOL(This) \
  CR (                                        \
    This,                                     \
    DEVICE_PATH_PROPERTY_DATA,                \
    Protocol,                                 \
    DEVICE_PATH_PROPERTY_DATA_SIGNATURE       \
    )

// DEVICE_PATH_PROPERTY_DATABASE
typedef struct {
  UINTN                                         Signature;
  LIST_ENTRY                                    Nodes;
  EFI_DEVICE_PATH_PROPERTY_DATABASE_PROTOCOL    Protocol;
  BOOLEAN                                       Modified;
} DEVICE_PATH_PROPERTY_DATA;

#define APPLE_PATH_PROPERTIES_VARIABLE_NAME    L"AAPL,PathProperties"
#define APPLE_PATH_PROPERTY_VARIABLE_MAX_SIZE  768
#define APPLE_PATH_PROPERTY_VARIABLE_MAX_NUM   0x10000

#define EFI_DEVICE_PATH_PROPERTY_NODE_SIGNATURE  \
  SIGNATURE_32 ('D', 'p', 'n', '\0')

#define PROPERTY_NODE_FROM_LIST_ENTRY(Entry)   \
  ((EFI_DEVICE_PATH_PROPERTY_NODE *)(          \
    CR (                                       \
      Entry,                                   \
      EFI_DEVICE_PATH_PROPERTY_NODE_HDR,       \
      Link,                                    \
      EFI_DEVICE_PATH_PROPERTY_NODE_SIGNATURE  \
      )                                        \
    ))

#define EFI_DEVICE_PATH_PROPERTY_NODE_SIZE(Node)  \
  (sizeof (EFI_DEVICE_PATH_PROPERTY_BUFFER_NODE_HDR) + GetDevicePathSize (&(Node)->DevicePath))

// EFI_DEVICE_PATH_PROPERTY_NODE_HDR
typedef struct {
  UINTN         Signature;          ///<
  LIST_ENTRY    Link;               ///<
  UINTN         NumberOfProperties; ///<
  LIST_ENTRY    Properties;         ///<
} EFI_DEVICE_PATH_PROPERTY_NODE_HDR;

// DEVICE_PATH_PROPERTY_NODE
typedef struct {
  EFI_DEVICE_PATH_PROPERTY_NODE_HDR    Hdr;        ///<
  EFI_DEVICE_PATH_PROTOCOL             DevicePath; ///<
} EFI_DEVICE_PATH_PROPERTY_NODE;

#define EFI_DEVICE_PATH_PROPERTY_SIGNATURE  \
  SIGNATURE_32 ('D', 'p', 'p', '\0')

#define EFI_DEVICE_PATH_PROPERTY_DATABASE_VERSION  1

#define EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY(Entry)  \
  (CR (                                                   \
    (Entry),                                             \
    EFI_DEVICE_PATH_PROPERTY,                            \
    Link,                                                \
    EFI_DEVICE_PATH_PROPERTY_SIGNATURE                   \
    ))

#define EFI_DEVICE_PATH_PROPERTY_SIZE(Property)  \
  ((Property)->Name->Size + (Property)->Value->Size)

#define EFI_DEVICE_PATH_PROPERTY_VALUE_SIZE(Property)  \
  ((Property)->Value->Size - sizeof (*(Property)->Value))

#define NEXT_EFI_DEVICE_PATH_PROPERTY(Property)                   \
  (EFI_DEVICE_PATH_PROPERTY *)(                                   \
    (UINTN)(Property) + EFI_DEVICE_PATH_PROPERTY_SIZE (Property)  \
    )

// EFI_DEVICE_PATH_PROPERTY
typedef struct {
  UINTN                            Signature; ///<
  LIST_ENTRY                       Link;      ///<
  EFI_DEVICE_PATH_PROPERTY_DATA    *Name;     ///<
  EFI_DEVICE_PATH_PROPERTY_DATA    *Value;    ///<
} EFI_DEVICE_PATH_PROPERTY;

// TODO: Move to own header
// C649D4F3-D502-4DAA-A139-394ACCF2A63B
// This protocol describes every thunderbolt device:
// - Thunderbolt Inter-domain Boundary
// - Thunderbolt Device
// TODO: explore this. Need to RE Vendor/Apple/ThunderboltPkg drivers, ThunderboltNhi in particular.
#define APPLE_THUNDERBOLT_NATIVE_HOST_INTERFACE_PROTOCOL_GUID \
  { 0xC649D4F3, 0xD502, 0x4DAA,                               \
    { 0xA1, 0x39, 0x39, 0x4A, 0xCC, 0xF2, 0xA6, 0x3B } }

EFI_GUID  mAppleThunderboltNativeHostInterfaceProtocolGuid = APPLE_THUNDERBOLT_NATIVE_HOST_INTERFACE_PROTOCOL_GUID;

// InternalGetPropertyNode
STATIC
EFI_DEVICE_PATH_PROPERTY_NODE *
InternalGetPropertyNode (
  IN DEVICE_PATH_PROPERTY_DATA  *DevicePathPropertyData,
  IN EFI_DEVICE_PATH_PROTOCOL   *DevicePath
  )
{
  LIST_ENTRY  *Node;
  UINTN       DevicePathSize;
  UINTN       DevicePathSize2;

  Node           = GetFirstNode (&DevicePathPropertyData->Nodes);
  DevicePathSize = GetDevicePathSize (DevicePath);

  while (!IsNull (&DevicePathPropertyData->Nodes, Node)) {
    DevicePathSize2 = GetDevicePathSize (&PROPERTY_NODE_FROM_LIST_ENTRY (Node)->DevicePath);

    if (  (DevicePathSize == DevicePathSize2)
       && (CompareMem (DevicePath, &PROPERTY_NODE_FROM_LIST_ENTRY (Node)->DevicePath, DevicePathSize) == 0))
    {
      return PROPERTY_NODE_FROM_LIST_ENTRY (Node);
    }

    Node = GetNextNode (&DevicePathPropertyData->Nodes, Node);
  }

  return NULL;
}

// InternalGetProperty
STATIC
EFI_DEVICE_PATH_PROPERTY *
InternalGetProperty (
  IN EFI_DEVICE_PATH_PROPERTY_NODE  *Node,
  IN CONST CHAR16                   *Name
  )
{
  LIST_ENTRY  *Property;

  Property = GetFirstNode (&Node->Hdr.Properties);

  while (!IsNull (&Node->Hdr.Properties, Property)) {
    if (StrCmp (Name, (CONST CHAR16 *)&EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property)->Name->Data[0]) == 0) {
      return EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property);
    }

    Property = GetNextNode (&Node->Hdr.Properties, Property);
  }

  return NULL;
}

// InternalSyncWithThunderboltDevices
STATIC
VOID
InternalSyncWithThunderboltDevices (
  VOID
  )
{
  EFI_STATUS  Status;
  UINTN       NumberHandles;
  EFI_HANDLE  *Buffer;
  UINTN       Index;
  VOID        *Interface;

  Buffer = NULL;
  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &mAppleThunderboltNativeHostInterfaceProtocolGuid,
                  NULL,
                  &NumberHandles,
                  &Buffer
                  );

  if (!EFI_ERROR (Status)) {
    for (Index = 0; Index < NumberHandles; ++Index) {
      Status = gBS->HandleProtocol (
                      Buffer[Index],
                      &mAppleThunderboltNativeHostInterfaceProtocolGuid,
                      &Interface
                      );

      if (!EFI_ERROR (Status)) {
        if (*(UINT32 *)((UINTN)Interface + sizeof (UINT32)) == 0) {
          (*(VOID (EFIAPI **)(VOID *))((UINTN)Interface + 232))(Interface);
        }
      }
    }

    FreePool (Buffer);
  }
}

// DppDbGetProperty

/** Locates a device property in the database and returns its value into Value.

  @param[in]      This        A pointer to the protocol instance.
  @param[in]      DevicePath  The device path of the device to get the property
                              of.
  @param[in]      Name        The Name of the requested property.
  @param[out]     Value       The Buffer allocated by the caller to return the
                              value of the property into.
  @param[in,out]  Size        On input the size of the allocated Value Buffer.
                              On output the size required to fill the Buffer.

  @return                       The status of the operation is returned.
  @retval EFI_BUFFER_TOO_SMALL  The memory required to return the value exceeds
                                the size of the allocated Buffer.
                                The required size to complete the operation has
                                been returned into Size.
  @retval EFI_NOT_FOUND         The given device path does not have a property
                                with the specified Name.
  @retval EFI_SUCCESS           The operation completed successfully and the
                                Value Buffer has been filled.
**/
EFI_STATUS
EFIAPI
DppDbGetProperty (
  IN     EFI_DEVICE_PATH_PROPERTY_DATABASE_PROTOCOL  *This,
  IN     EFI_DEVICE_PATH_PROTOCOL                    *DevicePath,
  IN     CONST CHAR16                                *Name,
  OUT    VOID                                        *Value OPTIONAL,
  IN OUT UINTN                                       *Size
  )
{
  DEVICE_PATH_PROPERTY_DATA      *Database;
  EFI_DEVICE_PATH_PROPERTY_NODE  *Node;
  EFI_DEVICE_PATH_PROPERTY       *Property;
  UINTN                          PropertySize;
  BOOLEAN                        BufferTooSmall;

  Database = PROPERTY_DATABASE_FROM_PROTOCOL (This);
  Node     = InternalGetPropertyNode (Database, DevicePath);
  if (Node == NULL) {
    return EFI_NOT_FOUND;
  }

  Property = InternalGetProperty (Node, Name);
  if (Property == NULL) {
    return EFI_NOT_FOUND;
  }

  PropertySize   = EFI_DEVICE_PATH_PROPERTY_VALUE_SIZE (Property);
  BufferTooSmall = (PropertySize > *Size) || ((Value == NULL) && (PropertySize > 0));
  *Size          = PropertySize;

  if (!BufferTooSmall) {
    CopyMem (Value, &Property->Value->Data[0], PropertySize);
    return EFI_SUCCESS;
  }

  return EFI_BUFFER_TOO_SMALL;
}

// DppDbSetProperty

/** Sets the sepcified property of the given device path to the provided Value.

  @param[in] This        A pointer to the protocol instance.
  @param[in] DevicePath  The device path of the device to set the property of.
  @param[in] Name        The Name of the desired property.
  @param[in] Value       The Buffer holding the value to set the property to.
  @param[in] Size        The size of the Value Buffer.

  @return                       The status of the operation is returned.
  @retval EFI_OUT_OF_RESOURCES  The memory necessary to complete the operation
                                could not be allocated.
  @retval EFI_SUCCESS           The operation completed successfully and the
                                Value Buffer has been filled.
**/
EFI_STATUS
EFIAPI
DppDbSetProperty (
  IN EFI_DEVICE_PATH_PROPERTY_DATABASE_PROTOCOL  *This,
  IN EFI_DEVICE_PATH_PROTOCOL                    *DevicePath,
  IN CONST CHAR16                                *Name,
  IN VOID                                        *Value,
  IN UINTN                                       Size
  )
{
  DEVICE_PATH_PROPERTY_DATA      *Database;
  EFI_DEVICE_PATH_PROPERTY_NODE  *Node;
  UINTN                          DevicePathSize;
  EFI_DEVICE_PATH_PROPERTY       *Property;
  UINTN                          PropertyNameSize;
  UINTN                          PropertyValueSize;
  EFI_DEVICE_PATH_PROPERTY       *OldProperty;
  BOOLEAN                        NewNode;

  PropertyNameSize = StrSize (Name);
  if ((PropertyNameSize > MAX_UINT32 - sizeof (*Property->Name)) ||
      (Size > MAX_UINT32 - sizeof (*Property->Value)))
  {
    return EFI_BAD_BUFFER_SIZE;
  }

  PropertyNameSize += sizeof (*Property->Name);
  PropertyValueSize = sizeof (*Property->Value) + Size;
  Database          = PROPERTY_DATABASE_FROM_PROTOCOL (This);
  Node              = InternalGetPropertyNode (Database, DevicePath);
  NewNode           = Node == NULL;
  OldProperty       = NewNode ? NULL : InternalGetProperty (Node, Name);

  if ((OldProperty != NULL) && (OldProperty->Value->Size == PropertyValueSize) &&
      (CompareMem (OldProperty->Value->Data, Value, Size) == 0))
  {
    return EFI_SUCCESS;
  }

  Property = AllocateZeroPool (sizeof (*Property));
  if (Property == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Property->Name  = AllocatePool (PropertyNameSize);
  Property->Value = AllocatePool (PropertyValueSize);
  if ((Property->Name == NULL) || (Property->Value == NULL)) {
    goto AllocationFailed;
  }

  if (NewNode) {
    DevicePathSize = GetDevicePathSize (DevicePath);
    if (DevicePathSize > MAX_UINTN - sizeof (*Node)) {
      goto AllocationFailed;
    }

    Node = AllocateZeroPool (sizeof (*Node) + DevicePathSize);
    if (Node == NULL) {
      goto AllocationFailed;
    }

    Node->Hdr.Signature = EFI_DEVICE_PATH_PROPERTY_NODE_SIGNATURE;
    InitializeListHead (&Node->Hdr.Properties);
    CopyMem (&Node->DevicePath, DevicePath, DevicePathSize);
    InsertTailList (&Database->Nodes, &Node->Hdr.Link);
  }

  Property->Signature = EFI_DEVICE_PATH_PROPERTY_SIGNATURE;

  CopyMem (&Property->Name->Data[0], Name, PropertyNameSize - sizeof (*Property->Name));
  Property->Name->Size = (UINT32)PropertyNameSize;

  CopyMem (&Property->Value->Data[0], Value, Size);
  Property->Value->Size = (UINT32)PropertyValueSize;

  InsertTailList (&Node->Hdr.Properties, &Property->Link);

  if (OldProperty != NULL) {
    RemoveEntryList (&OldProperty->Link);
    FreePool (OldProperty->Name);
    FreePool (OldProperty->Value);
    FreePool (OldProperty);
  } else {
    ++Node->Hdr.NumberOfProperties;
  }

  Database->Modified = TRUE;
  return EFI_SUCCESS;

AllocationFailed:
  if (Property->Name != NULL) {
    FreePool (Property->Name);
  }

  if (Property->Value != NULL) {
    FreePool (Property->Value);
  }

  FreePool (Property);
  return EFI_OUT_OF_RESOURCES;
}

// DppDbRemoveProperty

/** Removes the sepcified property from the given device path.

  @param[in] This        A pointer to the protocol instance.
  @param[in] DevicePath  The device path of the device to set the property of.
  @param[in] Name        The Name of the desired property.

  @return                The status of the operation is returned.
  @retval EFI_NOT_FOUND  The given device path does not have a property with
                         the specified Name.
  @retval EFI_SUCCESS    The operation completed successfully.
**/
EFI_STATUS
EFIAPI
DppDbRemoveProperty (
  IN EFI_DEVICE_PATH_PROPERTY_DATABASE_PROTOCOL  *This,
  IN EFI_DEVICE_PATH_PROTOCOL                    *DevicePath,
  IN CONST CHAR16                                *Name
  )
{
  DEVICE_PATH_PROPERTY_DATA      *DevicePathPropertyData;
  EFI_DEVICE_PATH_PROPERTY_NODE  *Node;
  EFI_DEVICE_PATH_PROPERTY       *Property;

  DevicePathPropertyData = PROPERTY_DATABASE_FROM_PROTOCOL (This);
  Node                   = InternalGetPropertyNode (DevicePathPropertyData, DevicePath);
  if (Node == NULL) {
    return EFI_NOT_FOUND;
  }

  Property = InternalGetProperty (Node, Name);
  if (Property == NULL) {
    return EFI_NOT_FOUND;
  }

  DevicePathPropertyData->Modified = TRUE;

  RemoveEntryList (&Property->Link);

  --Node->Hdr.NumberOfProperties;

  FreePool (Property->Name);
  FreePool (Property->Value);
  FreePool (Property);

  if (Node->Hdr.NumberOfProperties == 0) {
    RemoveEntryList (&Node->Hdr.Link);

    FreePool (Node);
  }

  return EFI_SUCCESS;
}

// DppDbGetPropertyBuffer

/** Returns a Buffer of all device properties into Buffer.

  @param[in]      This    A pointer to the protocol instance.
  @param[out]     Buffer  The Buffer allocated by the caller to return the
                          property Buffer into.
  @param[in,out]  Size    On input the size of the allocated Buffer.
                          On output the size required to fill the Buffer.

  @return                       The status of the operation is returned.
  @retval EFI_BUFFER_TOO_SMALL  The memory required to return the value exceeds
                                the size of the allocated Buffer.
                                The required size to complete the operation has
                                been returned into Size.
  @retval EFI_SUCCESS           The operation completed successfully.
**/
EFI_STATUS
EFIAPI
DppDbGetPropertyBuffer (
  IN     EFI_DEVICE_PATH_PROPERTY_DATABASE_PROTOCOL  *This,
  OUT    EFI_DEVICE_PATH_PROPERTY_BUFFER             *Buffer OPTIONAL,
  IN OUT UINTN                                       *Size
  )
{
  LIST_ENTRY                                *Nodes;
  LIST_ENTRY                                *NodeWalker;
  UINTN                                     BufferSize;
  LIST_ENTRY                                *Property;
  UINT64                                    TotalSize;
  UINT32                                    NumberOfNodes;
  UINT8                                     *NodeStart;
  EFI_DEVICE_PATH_PROPERTY_BUFFER_NODE_HDR  Header;
  UINT8                                     *BufferPtr;
  BOOLEAN                                   BufferTooSmall;

  Nodes = &(PROPERTY_DATABASE_FROM_PROTOCOL (This))->Nodes;

  if (IsListEmpty (Nodes)) {
    *Size = 0;
    return EFI_SUCCESS;
  }

  if (PcdGetBool (PcdEnableAppleThunderboltSync)) {
    InternalSyncWithThunderboltDevices ();
  }

  NodeWalker    = GetFirstNode (Nodes);
  TotalSize     = sizeof (*Buffer);
  NumberOfNodes = 0;

  while (!IsNull (Nodes, NodeWalker)) {
    Property = GetFirstNode (&PROPERTY_NODE_FROM_LIST_ENTRY (NodeWalker)->Hdr.Properties);

    while (!IsNull (&PROPERTY_NODE_FROM_LIST_ENTRY (NodeWalker)->Hdr.Properties, Property)) {
      TotalSize += (UINT64)EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property)->Name->Size
                   + EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property)->Value->Size;
      Property = GetNextNode (&PROPERTY_NODE_FROM_LIST_ENTRY (NodeWalker)->Hdr.Properties, Property);
    }

    TotalSize += sizeof (Header) + (UINT64)GetDevicePathSize (&PROPERTY_NODE_FROM_LIST_ENTRY (NodeWalker)->DevicePath);
    if (TotalSize > MAX_UINT32) {
      return EFI_BAD_BUFFER_SIZE;
    }

    NodeWalker = GetNextNode (Nodes, NodeWalker);

    ++NumberOfNodes;
  }

  BufferSize = (UINTN)TotalSize;
  DEBUG ((DEBUG_VERBOSE, "Saving to %p, given %u, requested %u\n", Buffer, (UINT32)*Size, (UINT32)BufferSize));

  BufferTooSmall = (Buffer == NULL) || (*Size < BufferSize);
  *Size          = BufferSize;
  if (BufferTooSmall) {
    return EFI_BUFFER_TOO_SMALL;
  }

  Buffer->Size          = (UINT32)BufferSize;
  Buffer->Version       = EFI_DEVICE_PATH_PROPERTY_DATABASE_VERSION;
  Buffer->NumberOfNodes = NumberOfNodes;

  NodeWalker = GetFirstNode (Nodes);

  NodeStart = (UINT8 *)Buffer->Nodes;

  while (!IsNull (Nodes, NodeWalker)) {
    BufferSize = GetDevicePathSize (&PROPERTY_NODE_FROM_LIST_ENTRY (NodeWalker)->DevicePath);

    CopyMem (
      NodeStart + sizeof (Header),
      &PROPERTY_NODE_FROM_LIST_ENTRY (NodeWalker)->DevicePath,
      BufferSize
      );

    Header.NumberOfProperties = (UINT32)PROPERTY_NODE_FROM_LIST_ENTRY (NodeWalker)->Hdr.NumberOfProperties;

    Property = GetFirstNode (&PROPERTY_NODE_FROM_LIST_ENTRY (NodeWalker)->Hdr.Properties);

    BufferSize += sizeof (Header);
    BufferPtr   = NodeStart + BufferSize;

    while (!IsNull (&PROPERTY_NODE_FROM_LIST_ENTRY (NodeWalker)->Hdr.Properties, Property)) {
      CopyMem (
        BufferPtr,
        EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property)->Name,
        EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property)->Name->Size
        );

      CopyMem (
        BufferPtr + (EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property))->Name->Size,
        EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property)->Value,
        EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property)->Value->Size
        );

      BufferPtr  += EFI_DEVICE_PATH_PROPERTY_SIZE (EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property));
      BufferSize += EFI_DEVICE_PATH_PROPERTY_SIZE (EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (Property));
      Property    = GetNextNode (
                      &PROPERTY_NODE_FROM_LIST_ENTRY (NodeWalker)->Hdr.Properties,
                      Property
                      );
    }

    Header.Size = (UINT32)BufferSize;
    CopyMem (NodeStart, &Header, sizeof (Header));
    NodeStart += BufferSize;

    NodeWalker = GetNextNode (Nodes, NodeWalker);
  }

  return EFI_SUCCESS;
}

//
// A NULL database validates the complete stream before any properties are installed.
//
STATIC
EFI_STATUS
InternalWalkProperties (
  IN EFI_DEVICE_PATH_PROPERTY_BUFFER  *Buffer,
  IN DEVICE_PATH_PROPERTY_DATA        *Database OPTIONAL
  )
{
  UINT8                                     *Cursor;
  UINT8                                     *End;
  UINT8                                     *NodeEnd;
  EFI_DEVICE_PATH_PROPERTY_BUFFER_NODE_HDR  Header;
  EFI_DEVICE_PATH_PROTOCOL                  *Path;
  UINTN                                     NodeIndex;
  UINTN                                     Index;
  UINT32                                    NameSize;
  UINT32                                    ValueSize;
  UINT8                                     *Name;
  UINT8                                     *Character;
  CHAR16                                    *AlignedName;
  EFI_STATUS                                Status;

  Cursor = (UINT8 *)Buffer->Nodes;
  End    = (UINT8 *)Buffer + Buffer->Size;
  for (NodeIndex = 0; NodeIndex < Buffer->NumberOfNodes; ++NodeIndex) {
    if ((UINTN)(End - Cursor) < sizeof (Header)) {
      return EFI_COMPROMISED_DATA;
    }

    CopyMem (&Header, Cursor, sizeof (Header));
    if ((Header.Size < sizeof (Header) + sizeof (*Path)) || (Header.Size > (UINTN)(End - Cursor))) {
      return EFI_COMPROMISED_DATA;
    }

    NodeEnd = Cursor + Header.Size;
    Cursor += sizeof (Header);
    Path    = (EFI_DEVICE_PATH_PROTOCOL *)Cursor;
    if (!IsDevicePathValid (Path, (UINTN)(NodeEnd - Cursor))) {
      return EFI_COMPROMISED_DATA;
    }

    Cursor += GetDevicePathSize (Path);
    for (Index = 0; Index < Header.NumberOfProperties; ++Index) {
      if ((UINTN)(NodeEnd - Cursor) < sizeof (NameSize)) {
        return EFI_COMPROMISED_DATA;
      }

      NameSize = ReadUnaligned32 ((UINT32 *)Cursor);
      if ((NameSize < sizeof (NameSize) + sizeof (CHAR16)) || ((NameSize & 1) != 0) ||
          (NameSize > (UINTN)(NodeEnd - Cursor)))
      {
        return EFI_COMPROMISED_DATA;
      }

      Name    = Cursor + sizeof (NameSize);
      Cursor += NameSize;
      if ((ReadUnaligned16 ((UINT16 *)(Cursor - sizeof (CHAR16))) != 0) ||
          ((UINTN)(NodeEnd - Cursor) < sizeof (ValueSize)))
      {
        return EFI_COMPROMISED_DATA;
      }

      for (Character = Name; Character < Cursor - sizeof (CHAR16); Character += sizeof (CHAR16)) {
        if (ReadUnaligned16 ((UINT16 *)Character) == 0) {
          return EFI_COMPROMISED_DATA;
        }
      }

      ValueSize = ReadUnaligned32 ((UINT32 *)Cursor);
      if ((ValueSize < sizeof (ValueSize)) || (ValueSize > (UINTN)(NodeEnd - Cursor))) {
        return EFI_COMPROMISED_DATA;
      }

      if (Database != NULL) {
        AlignedName = AllocateCopyPool (NameSize - sizeof (NameSize), Name);
        if (AlignedName == NULL) {
          return EFI_OUT_OF_RESOURCES;
        }

        Status = Database->Protocol.SetProperty (
                                      &Database->Protocol,
                                      Path,
                                      AlignedName,
                                      Cursor + sizeof (ValueSize),
                                      ValueSize - sizeof (ValueSize)
                                      );
        FreePool (AlignedName);
        if (EFI_ERROR (Status)) {
          return Status;
        }
      }

      Cursor += ValueSize;
    }

    if (Cursor != NodeEnd) {
      return EFI_COMPROMISED_DATA;
    }
  }

  return Cursor == End ? EFI_SUCCESS : EFI_COMPROMISED_DATA;
}

// InternalReadEfiVariableProperties
STATIC
EFI_STATUS
InternalReadEfiVariableProperties (
  IN EFI_GUID                   *VendorGuid,
  OUT UINT32                    *ImportedChunks OPTIONAL,
  IN DEVICE_PATH_PROPERTY_DATA  *DevicePathPropertyData
  )
{
  EFI_STATUS  Status;

  CHAR16                           IndexBuffer[5];
  UINT32                           NumberOfVariables;
  UINT32                           VariableIndex;
  CHAR16                           VariableName[64];
  UINTN                            DataSize;
  UINTN                            BufferSize;
  UINTN                            CurrentBufferSize;
  EFI_DEVICE_PATH_PROPERTY_BUFFER  *Buffer;
  UINT8                            *BufferPtr;

  if (ImportedChunks != NULL) {
    *ImportedChunks = 0;
  }

  NumberOfVariables = 0;
  BufferSize        = 0;
  Status            = EFI_BUFFER_TOO_SMALL;

  while (Status == EFI_BUFFER_TOO_SMALL && NumberOfVariables < APPLE_PATH_PROPERTY_VARIABLE_MAX_NUM) {
    UnicodeSPrint (
      &IndexBuffer[0],
      sizeof (IndexBuffer),
      L"%04x",
      NumberOfVariables
      );

    StrCpyS (VariableName, ARRAY_SIZE (VariableName), APPLE_PATH_PROPERTIES_VARIABLE_NAME);
    StrCatS (VariableName, ARRAY_SIZE (VariableName), IndexBuffer);

    DataSize = 0;
    Status   = gRT->GetVariable (
                      VariableName,
                      VendorGuid,
                      NULL,
                      &DataSize,
                      NULL
                      );

    if (Status == EFI_NOT_FOUND) {
      break;
    }

    if (Status != EFI_BUFFER_TOO_SMALL) {
      return EFI_ERROR (Status) ? Status : EFI_COMPROMISED_DATA;
    }

    ++NumberOfVariables;
    if (BaseOverflowAddUN (BufferSize, DataSize, &BufferSize)) {
      //
      // Should never trigger due to BufferSize being 4G at least.
      //
      return EFI_OUT_OF_RESOURCES;
    }

    //
    // NumberOfVariables check is an extra caution here, writing 0x10000 variables
    // to NVRAM is pretty much impossible.
    //
  }

  //
  // Discard low size with forced approval. One-shot overrides are still consumed.
  //
  if (BufferSize < sizeof (EFI_DEVICE_PATH_PROPERTY_BUFFER)) {
    if (ImportedChunks != NULL) {
      *ImportedChunks = NumberOfVariables;
    }

    return EFI_SUCCESS;
  }

  Buffer = AllocateZeroPool (BufferSize);
  if (Buffer == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  BufferPtr         = (UINT8 *)Buffer;
  CurrentBufferSize = BufferSize;
  Status            = EFI_SUCCESS;

  for (VariableIndex = 0; VariableIndex < NumberOfVariables; ++VariableIndex) {
    UnicodeSPrint (
      &IndexBuffer[0],
      sizeof (IndexBuffer),
      L"%04x",
      VariableIndex
      );

    StrCpyS (VariableName, ARRAY_SIZE (VariableName), APPLE_PATH_PROPERTIES_VARIABLE_NAME);
    StrCatS (VariableName, ARRAY_SIZE (VariableName), IndexBuffer);

    DataSize = CurrentBufferSize;
    Status   = gRT->GetVariable (
                      VariableName,
                      VendorGuid,
                      NULL,
                      &DataSize,
                      BufferPtr
                      );

    if (EFI_ERROR (Status)) {
      break;
    }

    if (DataSize > CurrentBufferSize) {
      Status = EFI_BAD_BUFFER_SIZE;
      break;
    }

    BufferPtr         += DataSize;
    CurrentBufferSize -= DataSize;
  }

  //
  // Every chunk was read: one-shot overrides are consumed after the vendor database is saved, also when
  // their content is unusable (as Apple deletes them while reading). A read error keeps them.
  //
  if (!EFI_ERROR (Status) && (ImportedChunks != NULL)) {
    *ImportedChunks = NumberOfVariables;
  }

  if (!EFI_ERROR (Status) && (CurrentBufferSize == 0) &&
      (Buffer->Size == BufferSize) && (Buffer->Version == EFI_DEVICE_PATH_PROPERTY_DATABASE_VERSION))
  {
    Status = InternalWalkProperties (Buffer, NULL);
    if (Status == EFI_COMPROMISED_DATA) {
      FreePool (Buffer);
      return EFI_SUCCESS;
    }

    Status = InternalWalkProperties (Buffer, DevicePathPropertyData);
    if (EFI_ERROR (Status) && (ImportedChunks != NULL)) {
      *ImportedChunks = 0;
    }
  }

  FreePool (Buffer);
  return Status;
}

STATIC
VOID
InternalFreeDatabase (
  IN DEVICE_PATH_PROPERTY_DATA  *Database
  )
{
  EFI_DEVICE_PATH_PROPERTY_NODE  *Node;
  EFI_DEVICE_PATH_PROPERTY       *Property;

  while (!IsListEmpty (&Database->Nodes)) {
    Node = PROPERTY_NODE_FROM_LIST_ENTRY (GetFirstNode (&Database->Nodes));
    RemoveEntryList (&Node->Hdr.Link);
    while (!IsListEmpty (&Node->Hdr.Properties)) {
      Property = EFI_DEVICE_PATH_PROPERTY_FROM_LIST_ENTRY (GetFirstNode (&Node->Hdr.Properties));
      RemoveEntryList (&Property->Link);
      FreePool (Property->Name);
      FreePool (Property->Value);
      FreePool (Property);
    }

    FreePool (Node);
  }

  FreePool (Database);
}

STATIC EFI_DEVICE_PATH_PROPERTY_DATABASE_PROTOCOL  DppDbProtocolTemplate = {
  EFI_DEVICE_PATH_PROPERTY_DATABASE_PROTOCOL_REVISION,
  DppDbGetProperty,
  DppDbSetProperty,
  DppDbRemoveProperty,
  DppDbGetPropertyBuffer
};

typedef struct CHUNK_CHANGE_ CHUNK_CHANGE;

struct CHUNK_CHANGE_ {
  CHUNK_CHANGE    *Previous;
  EFI_GUID        *Guid;
  CHAR16          Name[64];
  VOID            *Data;
  UINTN           Size;
  UINT32          Attributes;
};

STATIC
EFI_STATUS
InternalChangeChunk (
  IN OUT CHUNK_CHANGE  **Changes,
  IN EFI_GUID          *Guid,
  IN UINT32            Index,
  IN UINTN             Size,
  IN UINT8             *Data OPTIONAL
  )
{
  CHUNK_CHANGE  *Change;
  EFI_STATUS    Status;
  UINT32        Attributes;

  Change = AllocateZeroPool (sizeof (*Change));
  if (Change == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Change->Guid = Guid;
  UnicodeSPrint (Change->Name, sizeof (Change->Name), L"%s%04x", APPLE_PATH_PROPERTIES_VARIABLE_NAME, Index);
  Status = GetVariable3 (Change->Name, Guid, &Change->Data, &Change->Size, &Change->Attributes);
  if ((Status == EFI_NOT_FOUND) && (Size != 0)) {
    Change->Size       = 0;
    Change->Attributes = 0;
  } else if (EFI_ERROR (Status)) {
    FreePool (Change);
    return Status;
  }

  Attributes = Size == 0 ? 0 : EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS;
  if ((Size != 0) && (Change->Size == Size) && (Attributes == Change->Attributes) &&
      (CompareMem (Change->Data, Data, Size) == 0))
  {
    FreePool (Change->Data);
    FreePool (Change);
    return EFI_SUCCESS;
  }

  Status = gRT->SetVariable (Change->Name, Guid, Attributes, Size, Data);
  if (EFI_ERROR (Status)) {
    if (Change->Data != NULL) {
      FreePool (Change->Data);
    }

    FreePool (Change);
  } else {
    Change->Previous = *Changes;
    *Changes         = Change;
  }

  return Status;
}

STATIC
VOID
InternalFinishChunks (
  IN CHUNK_CHANGE  *Change,
  IN BOOLEAN       Rollback
  )
{
  CHUNK_CHANGE  *Previous;
  EFI_STATUS    Status;

  while (Change != NULL) {
    Previous = Change->Previous;
    if (Rollback) {
      Status = gRT->SetVariable (Change->Name, Change->Guid, Change->Attributes, Change->Size, Change->Data);
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "OCDP: Could not restore %g:%s - %r\n", Change->Guid, Change->Name, Status));
      }
    }

    if (Change->Data != NULL) {
      FreePool (Change->Data);
    }

    FreePool (Change);
    Change = Previous;
  }
}

STATIC
EFI_STATUS
InternalPublishDatabase (
  IN DEVICE_PATH_PROPERTY_DATA  *Database,
  IN BOOLEAN                    Reinstall,
  OUT BOOLEAN                   *InUse
  )
{
  EFI_HANDLE  Handle;
  EFI_HANDLE  *Handles;
  VOID        **Original;
  UINTN       Count;
  UINTN       Index;
  EFI_STATUS  Status;
  EFI_STATUS  RestoreStatus;
  EFI_GUID    *Guid;

  *InUse = FALSE;
  Guid   = &gEfiDevicePathPropertyDatabaseProtocolGuid;
  Status = EFI_NOT_FOUND;
  if (Reinstall) {
    Status = gBS->LocateHandleBuffer (ByProtocol, Guid, NULL, &Count, &Handles);
  }

  if (Status == EFI_NOT_FOUND) {
    Handle = NULL;
    return gBS->InstallProtocolInterface (&Handle, Guid, EFI_NATIVE_INTERFACE, &Database->Protocol);
  }

  if (EFI_ERROR (Status)) {
    return Status;
  }

  if ((Count == 0) || (Count > MAX_UINTN / sizeof (*Original))) {
    FreePool (Handles);
    return EFI_DEVICE_ERROR;
  }

  Original = AllocatePool (Count * sizeof (*Original));
  if (Original == NULL) {
    FreePool (Handles);
    return EFI_OUT_OF_RESOURCES;
  }

  for (Index = 0; Index < Count; ++Index) {
    Status = gBS->HandleProtocol (Handles[Index], Guid, &Original[Index]);
    if (!EFI_ERROR (Status)) {
      Status = gBS->ReinstallProtocolInterface (Handles[Index], Guid, Original[Index], &Database->Protocol);
    }

    if (EFI_ERROR (Status)) {
      while (Index > 0) {
        --Index;
        RestoreStatus = gBS->ReinstallProtocolInterface (Handles[Index], Guid, &Database->Protocol, Original[Index]);
        if (EFI_ERROR (RestoreStatus)) {
          *InUse = TRUE;
          DEBUG ((DEBUG_ERROR, "OCDP: Protocol restore failed - %r\n", RestoreStatus));
        }
      }

      break;
    }
  }

  FreePool (Original);
  FreePool (Handles);
  return Status;
}

EFI_DEVICE_PATH_PROPERTY_DATABASE_PROTOCOL *
OcDevicePathPropertyInstallProtocol (
  IN BOOLEAN  Reinstall
  )
{
  EFI_STATUS  Status;

  EFI_DEVICE_PATH_PROPERTY_BUFFER             *Buffer;
  EFI_DEVICE_PATH_PROPERTY_DATABASE_PROTOCOL  *Protocol;
  UINT8                                       *BufferPtr;
  DEVICE_PATH_PROPERTY_DATA                   *DevicePathPropertyData;
  UINTN                                       DataSize;
  UINT32                                      ImportedChunks;
  UINT32                                      VariableIndex;
  UINTN                                       VariableSize;
  CHUNK_CHANGE                                *Changes;
  BOOLEAN                                     InUse;

  Changes = NULL;
  if (!Reinstall) {
    Status = gBS->LocateProtocol (
                    &gEfiDevicePathPropertyDatabaseProtocolGuid,
                    NULL,
                    (VOID *)&Protocol
                    );

    if (!EFI_ERROR (Status)) {
      return Protocol;
    }
  }

  DevicePathPropertyData = AllocateZeroPool (sizeof (*DevicePathPropertyData));
  if (DevicePathPropertyData == NULL) {
    return NULL;
  }

  DevicePathPropertyData->Signature = DEVICE_PATH_PROPERTY_DATA_SIGNATURE;

  CopyMem (
    &DevicePathPropertyData->Protocol,
    &DppDbProtocolTemplate,
    sizeof (DppDbProtocolTemplate)
    );

  InitializeListHead (&DevicePathPropertyData->Nodes);

  if (PcdGetBool (PcNvramInitDevicePropertyDatabase)) {
    Status = InternalReadEfiVariableProperties (
               &gAppleVendorVariableGuid,
               NULL,
               DevicePathPropertyData
               );

    if (EFI_ERROR (Status)) {
      InternalFreeDatabase (DevicePathPropertyData);
      return NULL;
    }

    DevicePathPropertyData->Modified = FALSE;

    Status = InternalReadEfiVariableProperties (
               &gAppleBootVariableGuid,
               &ImportedChunks,
               DevicePathPropertyData
               );

    if (EFI_ERROR (Status)) {
      InternalFreeDatabase (DevicePathPropertyData);
      return NULL;
    }

    if (DevicePathPropertyData->Modified) {
      DataSize = 0;
      Status   = DppDbGetPropertyBuffer (
                   &DevicePathPropertyData->Protocol,
                   NULL,
                   &DataSize
                   );

      if (Status != EFI_BUFFER_TOO_SMALL) {
        InternalFreeDatabase (DevicePathPropertyData);
        return NULL;
      }

      Buffer = AllocateZeroPool (DataSize);
      if (Buffer == NULL) {
        InternalFreeDatabase (DevicePathPropertyData);
        return NULL;
      }

      Status = DppDbGetPropertyBuffer (
                 &DevicePathPropertyData->Protocol,
                 Buffer,
                 &DataSize
                 );
      if (EFI_ERROR (Status)) {
        FreePool (Buffer);
        InternalFreeDatabase (DevicePathPropertyData);
        return NULL;
      }

      VariableIndex = 0;
      BufferPtr     = (UINT8 *)Buffer;
      if (DataSize > APPLE_PATH_PROPERTY_VARIABLE_MAX_NUM * APPLE_PATH_PROPERTY_VARIABLE_MAX_SIZE) {
        Status = EFI_BAD_BUFFER_SIZE;
      }

      while (!EFI_ERROR (Status) && (DataSize > 0)) {
        VariableSize = MIN (DataSize, APPLE_PATH_PROPERTY_VARIABLE_MAX_SIZE);
        Status       = InternalChangeChunk (&Changes, &gAppleVendorVariableGuid, VariableIndex, VariableSize, BufferPtr);
        BufferPtr   += VariableSize;
        DataSize    -= VariableSize;
        ++VariableIndex;
      }

      FreePool (Buffer);
      while (!EFI_ERROR (Status) && (VariableIndex < APPLE_PATH_PROPERTY_VARIABLE_MAX_NUM)) {
        Status = InternalChangeChunk (&Changes, &gAppleVendorVariableGuid, VariableIndex, 0, NULL);
        if (Status == EFI_NOT_FOUND) {
          Status = EFI_SUCCESS;
          break;
        }

        ++VariableIndex;
      }

      if (EFI_ERROR (Status)) {
        goto Rollback;
      }
    }

    while (ImportedChunks > 0) {
      --ImportedChunks;
      Status = InternalChangeChunk (&Changes, &gAppleBootVariableGuid, ImportedChunks, 0, NULL);
      //
      // An override that is already gone needs no deletion.
      //
      if (Status == EFI_NOT_FOUND) {
        Status = EFI_SUCCESS;
      }

      if (EFI_ERROR (Status)) {
        goto Rollback;
      }
    }

    DevicePathPropertyData->Modified = FALSE;
  }

  Status = InternalPublishDatabase (DevicePathPropertyData, Reinstall, &InUse);
  if (EFI_ERROR (Status)) {
    if (InUse) {
      // A firmware handle still references the replacement after a failed restore.
      InternalFinishChunks (Changes, TRUE);
      return NULL;
    }

    goto Rollback;
  }

  InternalFinishChunks (Changes, FALSE);
  return &DevicePathPropertyData->Protocol;

Rollback:
  DEBUG ((DEBUG_ERROR, "OCDP: Database update failed - %r\n", Status));
  InternalFinishChunks (Changes, TRUE);
  InternalFreeDatabase (DevicePathPropertyData);
  return NULL;
}
