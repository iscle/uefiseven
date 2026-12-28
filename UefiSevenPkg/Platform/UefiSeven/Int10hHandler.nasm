;------------------------------------------------------------------------------
; @file
; A minimal Int10h stub that allows the Windows 7 SP1 default VGA driver to
; switch to the 1024x768x32 video mode on devices that do not have a VGA ROM
; or Int10h handler.
;
; This is 16-bit real mode code. It is never run by UefiSeven, only copied to
; VGA ROM memory, after the information blocks prepared by C code.
;
; Adapted from VbeShim.asm from the Qemu project.
;
; Copyright (c) 2020, Seungjoo Kim
; Copyright (c) 2016, Dawid Ciecierski
; Copyright (c) 2014, Red Hat, Inc.
; Copyright (c) 2013 - 2014, Intel Corporation. All rights reserved.<BR>
;
; This program and the accompanying materials are licensed and made available
; under the terms and conditions of the BSD License which accompanies this
; distribution.  The full text of the license may be found at
; http://opensource.org/licenses/bsd-license.php
;
; THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS, WITHOUT
; WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
;
;------------------------------------------------------------------------------

#include "Int10h.h"

; Uncomment the following to enable serial console output on COM1
;%define INT10H_DEBUG

%macro DebugLog 1
%ifdef INT10H_DEBUG
  push       si
  mov        si, INT10H_HANDLER_OFFSET + (%1 - ASM_PFX(mInt10hHandler))
  call       SerialPrint
  pop        si
%endif
%endmacro

SECTION .text
BITS 16

global ASM_PFX(mInt10hHandler)
global ASM_PFX(mInt10hHandlerEnd)

ASM_PFX(mInt10hHandler):
  DebugLog   StrEntry

  test       ah, ah
  jz         SetModeLegacy
  cmp        ah, 0x4f
  jne        Return             ; not a VESA function, ignore it like a BIOS would

  cmp        al, 0x00
  je         GetInfo
  cmp        al, 0x01
  je         GetModeInfo
  cmp        al, 0x02
  je         SetMode
  cmp        al, 0x03
  je         GetMode

Unsupported:
  DebugLog   StrUnsupported
  mov        ax, 0x014f
Return:
  iret


; Function 4f00: Return Controller Information
;   ES:DI = buffer to fill in
GetInfo:
  DebugLog   StrGetInfo
  push       si
  mov        si, VBE_INFO_OFFSET
  jmp        CopyBlock


; Function 4f01: Return Mode Information
;   CX    = mode number, linear frame buffer bit may be set
;   ES:DI = buffer to fill in
GetModeInfo:
  DebugLog   StrGetModeInfo
  push       cx
  and        cx, ~VBE_MODE_LINEAR
  cmp        cx, VBE_MODE_NUMBER
  pop        cx                 ; does not affect flags
  jne        Unsupported
  push       si
  mov        si, VBE_MODE_INFO_OFFSET

CopyBlock:                      ; SI = block offset, original SI is on stack
  push       cx
  push       di
  push       ds
  push       cs
  pop        ds
  mov        cx, VBE_BLOCK_SIZE
  cld
  rep movsb
  pop        ds
  pop        di
  pop        cx
  pop        si

Success:
  DebugLog   StrSuccess
  mov        ax, 0x004f
  iret


; Function 4f02: Set Mode
;   BX    = mode number, bit 15 requests to preserve display memory and is
;           ignored as we never clear it. The mode was already set by firmware.
SetMode:
  DebugLog   StrSetMode
  push       bx
  and        bh, 0x7f
  cmp        bx, VBE_MODE_NUMBER | VBE_MODE_LINEAR
  pop        bx                 ; does not affect flags
  jne        Unsupported
  jmp        Success


; Function 4f03: Return Current Mode
;   BX    = returned mode number
GetMode:
  DebugLog   StrGetMode
  mov        bx, VBE_MODE_NUMBER | VBE_MODE_LINEAR
  jmp        Success


; Function 00: Set Mode (legacy). We only pretend to do something here.
;   AL    = mode number, bit 7 requests to preserve display memory
;   AL    = returned flag: 0x20 for modes above 7, 0x3f for 6, 0x30 for others
SetModeLegacy:
  DebugLog   StrSetModeLegacy
  and        al, 0x7f
  cmp        al, 0x07
  ja         SetModeLegacyAbove7
  cmp        al, 0x06
  mov        al, 0x30           ; does not affect flags
  jne        Return
  mov        al, 0x3f
  iret
SetModeLegacyAbove7:
  mov        al, 0x20
  iret


%ifdef INT10H_DEBUG
SerialPrint:                    ; SI = offset of a zero terminated string
  pusha
  push       ds
  push       cs
  pop        ds

  push       si
  mov        si, INT10H_HANDLER_OFFSET + (SerialSetup - ASM_PFX(mInt10hHandler))
  mov        cx, (SerialSetupEnd - SerialSetup) / 2
  cld
SerialSetupLoop:
  lodsw                         ; AL = register, AH = value
  mov        dx, 0x3f8
  add        dl, al
  mov        al, ah
  out        dx, al
  loop       SerialSetupLoop
  pop        si

SerialPrintLoop:
  mov        dx, 0x3f8 + 5      ; line status register
  in         al, dx
  test       al, 0x20           ; transmitter empty?
  jz         SerialPrintLoop
  lodsb
  test       al, al
  jz         SerialPrintDone
  mov        dx, 0x3f8
  out        dx, al
  jmp        SerialPrintLoop
SerialPrintDone:
  pop        ds
  popa
  ret

SerialSetup:                    ; register, value
  db         1, 0x00            ; disable interrupts
  db         3, 0x80            ; enable access to divisor
  db         0, 0x01            ; 115200 baud
  db         1, 0x00
  db         3, 0x03            ; 8 bits, no parity, one stop bit
  db         2, 0xc7            ; enable and clear FIFO
  db         4, 0x0b            ; DTR, RTS, OUT2
SerialSetupEnd:

StrEntry:         db 'InterruptHandlerEntry', 0x0a, 0
StrSuccess:       db 'Exit', 0x0a, 0
StrUnsupported:   db 'Unsupported', 0x0a, 0
StrGetInfo:       db 'GetInfo', 0x0a, 0
StrGetModeInfo:   db 'GetModeInfo', 0x0a, 0
StrSetMode:       db 'SetMode', 0x0a, 0
StrGetMode:       db 'GetMode', 0x0a, 0
StrSetModeLegacy: db 'SetModeLegacy', 0x0a, 0
%endif

ASM_PFX(mInt10hHandlerEnd):
