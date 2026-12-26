/** @file
  Generic code for compiler intrinsics.

  Copyright (c) 2020, vit9696. All rights reserved.
  SPDX-License-Identifier: BSD-3-Clause
**/

#include <Library/BaseLib.h>

GLOBAL_REMOVE_IF_UNREFERENCED BOOLEAN  gOcCompilerIntrinsicsLib;

typedef UINTN size_t;

#if defined (_MSC_EXTENSIONS) && !defined (__clang__) && !defined (__GNUC__)
void *
memset (
  void    *Buffer,
  int     Value,
  size_t  Length
  );

  #pragma intrinsic(memset)
  #pragma function(memset)
#endif
void *
memset (
  void    *Buffer,
  int     Value,
  size_t  Length
  )
{
  unsigned char  *d = Buffer;

  while (Length--) {
    *d++ = (unsigned char)Value;
  }

  return Buffer;
}

#if defined (_MSC_EXTENSIONS) && !defined (__clang__) && !defined (__GNUC__)
void *
memcpy (
  void        *DestinationBuffer,
  const void  *SourceBuffer,
  size_t      Length
  );

  #pragma intrinsic(memcpy)
  #pragma function(memcpy)
#endif
void *
memcpy (
  void        *DestinationBuffer,
  const void  *SourceBuffer,
  size_t      Length
  )
{
  unsigned char        *d = DestinationBuffer;
  unsigned char const  *s = SourceBuffer;

  while (Length--) {
    *d++ = *s++;
  }

  return DestinationBuffer;
}
