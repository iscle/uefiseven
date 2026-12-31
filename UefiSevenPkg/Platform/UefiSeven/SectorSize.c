/** @file

  Lets Windows 7 start from disks with sectors bigger than 512 bytes, such as
  SSDs that only have 4096-byte ones.

  Everything it needs to run from such a disk works, but when the kernel opens
  the SYSTEM registry hive it checks the sector size of its volume and gives up
  with STATUS_CANNOT_LOAD_REGISTRY_FILE if it is above 512. The check is skipped
  by changing the kernel in memory, right before it is started. Files on disk
  are never modified.

  Copyright (c) 2020, Seungjoo Kim
  Copyright (c) 2016, Dawid Ciecierski

  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

**/

#include "SectorSize.h"
#include "Util.h"

#include <IndustryStandard/PeImage.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/BlockIo.h>

#define WINDOWS_SECTOR_SIZE   512
#define KERNEL_SIZE_MIN       SIZE_4MB
#define KERNEL_SIZE_MAX       SIZE_16MB
#define MEMORY_MAP_SIZE       SIZE_64KB

//
//   cmp   eax, 200h                3D 00 02 00 00
//   jbe   sector_size_is_fine      76 xx             (becomes jmp, EB xx)
//   ...                            close the file
//   mov   edi, 0C0000218h          BF 18 02 00 C0
//
STATIC CONST UINT8            mCheck[]  = { 0x3D, 0x00, 0x02, 0x00, 0x00, 0x76 };
STATIC CONST UINT8            mError[]  = { 0x18, 0x02, 0x00, 0xC0 };
#define JUMP_OFFSET           (sizeof (mCheck) - 1)
#define ERROR_MAX_DISTANCE    32

STATIC EFI_EXIT_BOOT_SERVICES mExitBootServices;
// Memory can not be allocated once Windows has asked for the memory map
STATIC UINT8                  *mMemoryMap;


STATIC
VOID
SetExitBootServices (
  IN  EFI_EXIT_BOOT_SERVICES  Function
  )
{
  EFI_TPL   Tpl;

  Tpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  gBS->ExitBootServices = Function;
  gBS->Hdr.CRC32        = 0;
  gBS->CalculateCrc32 (gBS, gBS->Hdr.HeaderSize, &gBS->Hdr.CRC32);
  gBS->RestoreTPL (Tpl);
}


/**
  Returns size of the image if there is one at the given address and it could be
  the Windows kernel, and 0 otherwise.

**/
STATIC
UINTN
GetKernelSize (
  IN  CONST UINT8   *Image,
  IN  UINT64        MaxSize
  )
{
  CONST EFI_IMAGE_DOS_HEADER      *Dos = (CONST EFI_IMAGE_DOS_HEADER *)Image;
  CONST EFI_IMAGE_NT_HEADERS64    *Nt;
  UINT32                          Size;

  if ((Dos->e_magic != EFI_IMAGE_DOS_SIGNATURE)
    || (MaxSize < KERNEL_SIZE_MIN)
    || (Dos->e_lfanew < sizeof (*Dos))
    || (Dos->e_lfanew > EFI_PAGE_SIZE - sizeof (*Nt))
    )
  {
    return 0;
  }

  Nt = (CONST EFI_IMAGE_NT_HEADERS64 *)(Image + Dos->e_lfanew);
  if ((Nt->Signature != EFI_IMAGE_NT_SIGNATURE)
    || (Nt->FileHeader.Machine != IMAGE_FILE_MACHINE_X64)
    || (Nt->OptionalHeader.Magic != EFI_IMAGE_NT_OPTIONAL_HDR64_MAGIC)
    )
  {
    return 0;
  }

  Size = Nt->OptionalHeader.SizeOfImage;
  return ((Size >= KERNEL_SIZE_MIN) && (Size <= KERNEL_SIZE_MAX) && (Size <= MaxSize)) ? Size : 0;
}


STATIC
VOID
PatchKernel (
  IN OUT  UINT8   *Image,
  IN      UINTN   Size
  )
{
  UINT8   *Code;
  UINT8   *End = Image + Size - sizeof (mCheck) - ERROR_MAX_DISTANCE - sizeof (mError);
  UINTN   i;

  for (Code = Image; Code < End; Code++) {
    if ((*Code != mCheck[0]) || (CompareMem (Code, mCheck, sizeof (mCheck)) != 0)) {
      continue;
    }
    for (i = 0; i < ERROR_MAX_DISTANCE; i++) {
      if (CompareMem (Code + sizeof (mCheck) + i, mError, sizeof (mError)) == 0) {
        Code[JUMP_OFFSET] = 0xEB;
        return;
      }
    }
  }
}


/**
  Called by Windows after it has loaded the kernel and before it starts it.

**/
STATIC
EFI_STATUS
EFIAPI
PatchKernelAndExitBootServices (
  IN  EFI_HANDLE  ImageHandle,
  IN  UINTN       MapKey
  )
{
  EFI_STATUS              Status;
  EFI_MEMORY_DESCRIPTOR   *Entry;
  UINTN                   MapSize = MEMORY_MAP_SIZE;
  UINTN                   Key;
  UINTN                   EntrySize;
  UINT32                  EntryVersion;
  UINTN                   Offset;
  UINT64                  Address;
  UINT64                  End;
  UINTN                   Size;

  Status = gBS->GetMemoryMap (&MapSize, (EFI_MEMORY_DESCRIPTOR *)mMemoryMap, &Key, &EntrySize, &EntryVersion);
  if (!EFI_ERROR (Status)) {
    for (Offset = 0; Offset + EntrySize <= MapSize; Offset += EntrySize) {
      Entry = (EFI_MEMORY_DESCRIPTOR *)(mMemoryMap + Offset);
      // Types with the highest bit set are for use by OS loaders
      if ((Entry->Type != EfiLoaderCode) && (Entry->Type != EfiLoaderData) && (Entry->Type < 0x80000000)) {
        continue;
      }
      End = Entry->PhysicalStart + EFI_PAGES_TO_SIZE (Entry->NumberOfPages);
      for (Address = Entry->PhysicalStart; Address < End; Address += EFI_PAGE_SIZE) {
        Size = GetKernelSize ((UINT8 *)(UINTN)Address, End - Address);
        if (Size != 0) {
          PatchKernel ((UINT8 *)(UINTN)Address, Size);
        }
      }
    }
  }

  return mExitBootServices (ImageHandle, MapKey);
}


/**
  Tells whether there is an internal disk with sectors that are too big.

**/
STATIC
BOOLEAN
HaveLargeSectors (
  VOID
  )
{
  EFI_HANDLE              *Handles;
  UINTN                   Count;
  UINTN                   i;
  EFI_BLOCK_IO_PROTOCOL   *BlockIo;
  BOOLEAN                 Found = FALSE;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &Count, &Handles))) {
    return FALSE;
  }
  for (i = 0; (i < Count) && !Found; i++) {
    Found = !EFI_ERROR (gBS->HandleProtocol (Handles[i], &gEfiBlockIoProtocolGuid, (VOID **)&BlockIo))
            && BlockIo->Media->MediaPresent
            && !BlockIo->Media->RemovableMedia
            && (BlockIo->Media->BlockSize > WINDOWS_SECTOR_SIZE);
  }
  FreePool (Handles);

  return Found;
}


/**
  Makes sure that Windows accepts disks with big sectors, if there are any.

**/
VOID
AllowLargeSectors (
  VOID
  )
{
  if (HaveLargeSectors ()) {
    PrintDebug (L"Found a disk with sectors bigger than %u bytes, Windows will be made to accept it\n",
      WINDOWS_SECTOR_SIZE);
    mMemoryMap = AllocatePool (MEMORY_MAP_SIZE);
    if (mMemoryMap == NULL) {
      return;
    }
    mExitBootServices = gBS->ExitBootServices;
    SetExitBootServices (PatchKernelAndExitBootServices);
  }
}


/**
  Has to be called if Windows was not started, we are about to be unloaded.

**/
VOID
UndoAllowLargeSectors (
  VOID
  )
{
  if (mExitBootServices != NULL) {
    SetExitBootServices (mExitBootServices);
    mExitBootServices = NULL;
    FreePool (mMemoryMap);
  }
}
