/** @file

  Copyright (c) 2020, Seungjoo Kim
  Copyright (c) 2016, Dawid Ciecierski

  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

**/

#include "VgaRom.h"
#include "Display.h"
#include "Int10h.h"
#include "Util.h"

#include <IndustryStandard/LegacyVgaBios.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MtrrLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include <Protocol/LegacyRegion.h>
#include <Protocol/LegacyRegion2.h>


#define IVT_ADDRESS       0x00000
#define VGA_ROM_ADDRESS   0xC0000
#define VGA_ROM_SIZE      0x10000
#define FIXED_MTRR_SIZE   0x20000

#pragma pack(1)
typedef struct {
  UINT16          Offset;
  UINT16          Segment;
} IVT_ENTRY;

typedef struct {
  VBE_INFO        Info;
  VBE_MODE_INFO   ModeInfo;
} VBE_BLOCKS;
#pragma pack()

STATIC_ASSERT (OFFSET_OF (VBE_BLOCKS, Info) == VBE_INFO_OFFSET, "Layout does not match the handler");
STATIC_ASSERT (OFFSET_OF (VBE_BLOCKS, ModeInfo) == VBE_MODE_INFO_OFFSET, "Layout does not match the handler");
STATIC_ASSERT (sizeof (VBE_BLOCKS) == INT10H_HANDLER_OFFSET, "Layout does not match the handler");

// Real mode code, see Int10hHandler.nasm
extern CONST UINT8    mInt10hHandler[];
extern CONST UINT8    mInt10hHandlerEnd[];

STATIC EFI_STATUS           mIvtStatus  = EFI_NOT_READY;
STATIC volatile IVT_ENTRY   *mInt10hEntry;


/**
  Claims real mode IVT memory area before any allocation can grab it.
  This can be done as the IDT has already been initialized so we can overwrite
  the IVT.

**/
VOID
ClaimIvt (
  VOID
  )
{
  EFI_PHYSICAL_ADDRESS    IvtAddress = IVT_ADDRESS;

  // Try freeing it in case it has already been allocated.
  gBS->FreePages (IvtAddress, 1);
  mIvtStatus = gBS->AllocatePages (AllocateAddress, EfiBootServicesCode, 1, &IvtAddress);

  mInt10hEntry = (volatile IVT_ENTRY *)(UINTN)IVT_ADDRESS + 0x10;
}


/**
  Checks if an Int10h handler is already defined in the Interrupt Vector Table
  (IVT), points to somewhere within VGA ROM memory and this memory is not filled
  with protective opcodes.

**/
BOOLEAN
IsInt10hHandlerDefined (
  VOID
  )
{
  UINTN     Address;
  UINT8     Opcode;
  BOOLEAN   IsDefined = FALSE;

  Address = ((UINTN)mInt10hEntry->Segment << 4) + mInt10hEntry->Offset;
  if ((Address >= VGA_ROM_ADDRESS) && (Address < VGA_ROM_ADDRESS + VGA_ROM_SIZE)) {
    Opcode    = *(volatile UINT8 *)Address;
    IsDefined = (Opcode != 0xFF) && (Opcode != 0x00);
  }
  PrintDebug (L"Int10h IVT entry %04x:%04x points at %s handler\n",
    mInt10hEntry->Segment, mInt10hEntry->Offset, IsDefined ? L"a valid" : L"no");

  return IsDefined;
}


/**
  Checks if VGA ROM memory can be written to.

**/
STATIC
BOOLEAN
IsVgaRomWritable (
  VOID
  )
{
  volatile UINT8  *TestPtr = (volatile UINT8 *)(UINTN)VGA_ROM_ADDRESS;
  UINT8           OldValue = *TestPtr;
  BOOLEAN         IsWritable;

  //
  // Flush the cache line before reading back as otherwise write-protected
  // memory could appear writable if it happens to be cached.
  //
  *TestPtr = (UINT8)(OldValue + 1);
  AsmFlushCacheLine ((VOID *)TestPtr);
  IsWritable = (OldValue != *TestPtr);

  *TestPtr = OldValue;
  AsmFlushCacheLine ((VOID *)TestPtr);

  return IsWritable;
}


/**
  Unlocks VGA ROM memory for writing or locks it to prevent writes. Tries a
  number of approaches and checks the memory after each of them, as results
  reported by firmware can not be trusted.

  @param[in] Writable       Desired state.

  @retval EFI_SUCCESS       Memory is in the desired state.
  @retval EFI_DEVICE_ERROR  None of the approaches worked.

**/
STATIC
EFI_STATUS
SetVgaRomWritable (
  IN  BOOLEAN   Writable
  )
{
  EFI_LEGACY_REGION_PROTOCOL    *LegacyRegion;
  EFI_LEGACY_REGION2_PROTOCOL   *LegacyRegion2;
  UINT32                        Granularity;
  CONST CHAR16                  *State = Writable ? L"writable" : L"read-only";

  if (IsVgaRomWritable () == Writable) {
    PrintDebug (L"VGA ROM memory is already %s\n", State);
    return EFI_SUCCESS;
  }

  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiLegacyRegionProtocolGuid, NULL, (VOID **)&LegacyRegion))) {
    (Writable ? LegacyRegion->UnLock : LegacyRegion->Lock) (LegacyRegion, VGA_ROM_ADDRESS, VGA_ROM_SIZE, &Granularity);
    if (IsVgaRomWritable () == Writable) {
      PrintDebug (L"Made VGA ROM memory %s with EfiLegacyRegionProtocol\n", State);
      return EFI_SUCCESS;
    }
  }

  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiLegacyRegion2ProtocolGuid, NULL, (VOID **)&LegacyRegion2))) {
    (Writable ? LegacyRegion2->UnLock : LegacyRegion2->Lock) (LegacyRegion2, VGA_ROM_ADDRESS, VGA_ROM_SIZE, &Granularity);
    if (IsVgaRomWritable () == Writable) {
      PrintDebug (L"Made VGA ROM memory %s with EfiLegacyRegion2Protocol\n", State);
      return EFI_SUCCESS;
    }
  }

  if (IsMtrrSupported ()) {
    MtrrSetMemoryAttribute (VGA_ROM_ADDRESS, FIXED_MTRR_SIZE, Writable ? CacheUncacheable : CacheWriteProtected);
    if (IsVgaRomWritable () == Writable) {
      PrintDebug (L"Made VGA ROM memory %s with MTRRs\n", State);
      return EFI_SUCCESS;
    }
  }

  PrintDebug (L"Unable to find a way to make VGA ROM memory %s\n", State);

  return EFI_DEVICE_ERROR;
}


/**
  Appends data to the buffer that follows VESA general information.

  @param[in]      Blocks    VESA information blocks being filled in.
  @param[in, out] Used      Number of bytes of the buffer already used.
  @param[in]      Data      Data to append.
  @param[in]      Size      Size of the data.

  @return                   Real mode address the data will have in VGA ROM.

**/
STATIC
UINT32
AppendVbeData (
  IN      VBE_BLOCKS    *Blocks,
  IN OUT  UINTN         *Used,
  IN      CONST VOID    *Data,
  IN      UINTN         Size
  )
{
  UINT8   *Target = &Blocks->Info.Buffer[*Used];

  CopyMem (Target, Data, Size);
  *Used += Size;

  return ((VGA_ROM_ADDRESS >> 4) << 16) | (UINT32)(Target - (UINT8 *)Blocks);
}


/**
  Fills in VESA-compatible information about the only supported video mode.
  Fields that are not mentioned are zero.
  (See VESA BIOS EXTENSION Core Functions Standard v3.0, p26+.)

  @param[out] Blocks        VESA information blocks to fill in.

  @retval EFI_SUCCESS       The operation was successful
  @retval EFI_UNSUPPORTED   VESA can not describe the current video mode.

**/
STATIC
EFI_STATUS
FillVbeBlocks (
  OUT VBE_BLOCKS    *Blocks
  )
{
  STATIC CONST CHAR8    Vendor[]    = "UefiSeven";
  STATIC CONST CHAR8    Product[]   = "Emulated VGA";
  STATIC CONST CHAR8    Revision[]  = "OVMF Int10h (fake)";
  STATIC CONST UINT16   Modes[]     = { VBE_MODE_NUMBER, 0xFFFF };

  VBE_INFO_BASE         *Info       = &Blocks->Info.Base;
  VBE_MODE_INFO         *ModeInfo   = &Blocks->ModeInfo;
  UINTN                 Used        = 0;
  UINT32                BytesPerScanLine;
  UINT32                OffsetX     = 0;
  UINT32                OffsetY     = 0;
  EFI_PHYSICAL_ADDRESS  ImageBase;

  ZeroMem (Blocks, sizeof (*Blocks));

  //
  // Center the image on screen using framebuffer offset. Screens that are
  // smaller than the image in a given direction are not offset in it.
  //
  if (mDisplayInfo.HorizontalResolution > VESA_WIDTH) {
    OffsetX = (mDisplayInfo.HorizontalResolution - VESA_WIDTH) / 2;
  }
  if (mDisplayInfo.VerticalResolution > VESA_HEIGHT) {
    OffsetY = (mDisplayInfo.VerticalResolution - VESA_HEIGHT) / 2;
  }
  BytesPerScanLine  = mDisplayInfo.PixelsPerScanLine * 4;
  ImageBase         = mDisplayInfo.FrameBufferBase + MultU64x32 (BytesPerScanLine, OffsetY) + OffsetX * 4;

  //
  // VESA can only describe a linear framebuffer which lies entirely
  // below 4GB and whose scan lines are shorter than 64KB.
  //
  if ((mDisplayInfo.FrameBufferBase == 0)
    || (ImageBase + MultU64x32 (BytesPerScanLine, VESA_HEIGHT) > SIZE_4GB)
    || (BytesPerScanLine > MAX_UINT16)
    )
  {
    PrintError (L"Framebuffer at %lx (%u bytes per line) can not be used with VESA\n",
      mDisplayInfo.FrameBufferBase, BytesPerScanLine);
    return EFI_UNSUPPORTED;
  }

  //
  // General information.
  //
  CopyMem (Info->Signature, "VESA", 4);
  Info->VesaVersion           = 0x0300;
  Info->Capabilities          = BIT0;   // DAC width supports 8-bit color mode
  Info->VideoMem64K           = (UINT16)((mDisplayInfo.FrameBufferSize + 65535) / 65536);
  Info->OemNameAddress        = AppendVbeData (Blocks, &Used, Vendor, sizeof (Vendor));
  Info->ModeListAddress       = AppendVbeData (Blocks, &Used, Modes, sizeof (Modes));
  Info->VendorNameAddress     = AppendVbeData (Blocks, &Used, Vendor, sizeof (Vendor));
  Info->ProductNameAddress    = AppendVbeData (Blocks, &Used, Product, sizeof (Product));
  Info->ProductRevAddress     = AppendVbeData (Blocks, &Used, Revision, sizeof (Revision));

  //
  // Mode information.
  //
  // bit0: mode supported by present hardware configuration
  // bit1: must be set for VBE v1.2+
  // bit3: color mode
  // bit4: graphics mode
  // bit5: mode not VGA-compatible (do not access VGA I/O ports and registers)
  // bit6: disable windowed memory mode = linear framebuffer only
  // bit7: linear framebuffer supported
  ModeInfo->ModeAttr                = BIT7 | BIT6 | BIT5 | BIT4 | BIT3 | BIT1 | BIT0;
  ModeInfo->Width                   = VESA_WIDTH;
  ModeInfo->Height                  = VESA_HEIGHT;
  ModeInfo->CharCellWidth           = 8;      // used to calculate resolution in text modes
  ModeInfo->CharCellHeight          = 16;     // used to calculate resolution in text modes
  ModeInfo->NumBanks                = 1;      // disable memory banking
  ModeInfo->LfbAddress              = (UINT32)ImageBase;
  ModeInfo->BytesPerScanLine        = (UINT16)BytesPerScanLine;
  ModeInfo->BytesPerScanLineLinear  = (UINT16)BytesPerScanLine;
  ModeInfo->NumPlanes               = 1;      // packed pixel mode
  ModeInfo->MemoryModel             = 6;      // Direct Color
  ModeInfo->DirectColorModeInfo     = BIT1;   // alpha bytes may be used by application
  ModeInfo->BitsPerPixel            = 32;     // 8+8+8+8 bits per channel
  ModeInfo->Vbe3                    = 0x01;   // reserved, always set to 1

  switch (mDisplayInfo.PixelFormat) {
    case PixelBlueGreenRedReserved8BitPerColor:
      ModeInfo->RedMaskPos          = 16;
      ModeInfo->BlueMaskPos         = 0;
      break;
    case PixelRedGreenBlueReserved8BitPerColor:
      ModeInfo->RedMaskPos          = 0;
      ModeInfo->BlueMaskPos         = 16;
      break;
    default:
      PrintError (L"Unsupported value of PixelFormat (%d)\n", mDisplayInfo.PixelFormat);
      return EFI_UNSUPPORTED;
  }
  ModeInfo->GreenMaskPos            = 8;
  ModeInfo->ReservedMaskPos         = 24;
  ModeInfo->RedMaskSize             = 8;
  ModeInfo->GreenMaskSize           = 8;
  ModeInfo->BlueMaskSize            = 8;
  ModeInfo->ReservedMaskSize        = 8;

  // The same again for linear modes of VBE 3.0
  CopyMem (&ModeInfo->RedMaskSizeLinear, &ModeInfo->RedMaskSize, 8);

  return EFI_SUCCESS;
}


/**
  Copies the Int10h handler to VGA ROM memory and points the IVT at it.

  @retval EFI_SUCCESS         The handler was installed.
  @retval EFI_ACCESS_DENIED   The handler was copied but the IVT points elsewhere
                              and can not be modified.
  @retval other               The handler was not installed.

**/
EFI_STATUS
InstallInt10hHandler (
  VOID
  )
{
  EFI_STATUS    Status;
  VBE_BLOCKS    Blocks;
  UINT8         *VgaRom     = (UINT8 *)(UINTN)VGA_ROM_ADDRESS;
  UINTN         HandlerSize = (UINTN)mInt10hHandlerEnd - (UINTN)mInt10hHandler;

  Status = FillVbeBlocks (&Blocks);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = SetVgaRomWritable (TRUE);
  if (EFI_ERROR (Status)) {
    PrintError (L"Unable to unlock VGA ROM memory at %04x\n", VGA_ROM_ADDRESS);
    return Status;
  }

  ZeroMem (VgaRom, VGA_ROM_SIZE);
  CopyMem (VgaRom, &Blocks, sizeof (Blocks));
  CopyMem (VgaRom + INT10H_HANDLER_OFFSET, mInt10hHandler, HandlerSize);

  // Not essential, hence no error if it fails
  SetVgaRomWritable (FALSE);

  if (!EFI_ERROR (mIvtStatus)) {
    mInt10hEntry->Segment = VGA_ROM_ADDRESS >> 4;
    mInt10hEntry->Offset  = INT10H_HANDLER_OFFSET;
  } else if ((mInt10hEntry->Segment != (VGA_ROM_ADDRESS >> 4)) || (mInt10hEntry->Offset != INT10H_HANDLER_OFFSET)) {
    PrintError (L"Unable to claim IVT area (error: %r), Int10h entry points at %04x:%04x instead of %04x:%04x\n",
      mIvtStatus, mInt10hEntry->Segment, mInt10hEntry->Offset, VGA_ROM_ADDRESS >> 4, INT10H_HANDLER_OFFSET);
    return EFI_ACCESS_DENIED;
  }

  return IsInt10hHandlerDefined () ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}
