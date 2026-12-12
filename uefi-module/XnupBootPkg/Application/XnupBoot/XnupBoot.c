/** @file
  Start the HakiOS loader from the XNUP payload the bootloader left in RAM.

  Why this file does not look at a fixed address: the payload sits inside the boot.img's kernel blob,
  right after the 3 MiB firmware volume (BootShim at +0, the volume at +0x70, the payload at
  +0x300070). Where the boot.img's kernel lands is the bootloader's choice, and it is not the
  address the v0/v2 header names (0x10008000): this phone's DRAM begins at 0x80000000, so the
  kernel lands at 0x80008000 and the payload at 0x80308070. Reading 0x10308070 -- which an earlier
  version of this file did -- is a read of an address outside DRAM: on this SoC that is an
  external abort, and the phone stops with nothing on the screen.

  So the payload is found by its magic, in memory that is really there: the fast path first
  (0x80308070, where the bootloader puts the kernel on a Qualcomm phone), then a scan of every
  region the firmware's own memory map calls conventional, at 16 bytes a step (the payload is 16-byte
  aligned), for the first 64 MiB of each -- the kernel blob lands at the start of DRAM.

  The stripes written to 0xB8000000 first are the oldest question of all: did this application run?
**/
#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/DebugLib.h>
#include <Protocol/LoadedImage.h>

STATIC VOID
Say (
  IN CONST CHAR16  *Fmt,
  ...
  )
{
  VA_LIST  Args;
  CHAR16   Line[200];

  VA_START (Args, Fmt);
  UnicodeVSPrint (Line, sizeof (Line), Fmt, Args);
  VA_END (Args);
  if (gST != NULL && gST->ConOut != NULL) {
    gST->ConOut->OutputString (gST->ConOut, Line);
    gST->ConOut->OutputString (gST->ConOut, L"\r\n");
  }
}

/*
 * Where the loader (arch/arm64/boot/src/payload.c) reads the container: it is built with this address
 * (-DPAYLOAD_BASE=), so whatever the bootloader's own address was, the container is put there before the
 * loader is started. 0x80308070 is DRAM 0x80000000 + kernel 0x8000 + shim 0x70 + volume 0x300000.
 */
#define LOADER_PAYLOAD  0x80308070ULL

#define PAYLOAD_MAGIC    0x50554E58u   /* "XNUP" */
#define PAYLOAD_MAX      0x04000000u
#define PAYLOAD_LIKELY   0x80308070ULL /* DRAM base 0x80000000 + kernel at 0x8000 + shim 0x70 + volume 0x300000 */
#define SCAN_STEP        16u           /* the payload is 16-byte aligned */
#define SCAN_MOST        (64u * 1024u * 1024u)

typedef struct { UINT32 Magic; UINT32 Size; } PAYLOAD_HEADER;
typedef struct { CHAR8 Name[16]; UINT32 Size; UINT32 Reserved; } PAYLOAD_ENTRY;

STATIC BOOLEAN
NameIs (
  IN CONST CHAR8  *Name,
  IN CONST CHAR8  *Want
  )
{
  UINTN A = 0, B = 0;

  while (A < 16 && Name[A] != 0) A++;
  while (Want[B] != 0) B++;
  return (BOOLEAN)(A == B && CompareMem (Name, Want, A) == 0);
}

/* A payload header that can be believed: the magic, and a size the entries could fit in. */
STATIC BOOLEAN
LooksLikePayload (
  IN UINT64  Address
  )
{
  PAYLOAD_HEADER  *Header = (PAYLOAD_HEADER *)(UINTN)Address;

  if (Header->Magic != PAYLOAD_MAGIC) {
    return FALSE;
  }
  if (Header->Size == 0 || Header->Size > PAYLOAD_MAX - sizeof (*Header)) {
    return FALSE;
  }
  /* (its first entry names a file: sixteen bytes of text, and a size that fits) */
  {
    PAYLOAD_ENTRY  *Entry = (PAYLOAD_ENTRY *)(Header + 1);
    UINTN           I, Text = 0;

    for (I = 0; I < 16 && Entry->Name[I] != 0; I++) {
      CHAR8 C = Entry->Name[I];

      if (C < 0x20 || C > 0x7e) {
        return FALSE;
      }
      Text++;
    }
    if (Text == 0 || Text > 15 || Entry->Size == 0 || Entry->Size > Header->Size) {
      return FALSE;
    }
  }
  return TRUE;
}

/* The payload by its magic, in memory that is there: the likely address, then the conventional regions. */
STATIC UINT64
FindPayload (
  VOID
  )
{
  EFI_STATUS             Status;
  UINTN                  Size = 0, MapKey, DescSize, Count;
  UINT32                 DescVer;
  EFI_MEMORY_DESCRIPTOR  *Map, *D;
  UINT64                 Found = 0;

  if (LooksLikePayload (PAYLOAD_LIKELY)) {
    Say (L"XnupBoot: payload at %lx", PAYLOAD_LIKELY);
    return PAYLOAD_LIKELY;
  }

  gBS->GetMemoryMap (&Size, NULL, &MapKey, &DescSize, &DescVer);
  Size += 4 * DescSize;
  Map   = AllocatePool (Size);
  if (Map == NULL) {
    return 0;
  }
  Status = gBS->GetMemoryMap (&Size, Map, &MapKey, &DescSize, &DescVer);
  if (EFI_ERROR (Status)) {
    FreePool (Map);
    return 0;
  }

  Count = Size / DescSize;
  for (D = Map; D < Map + Count && Found == 0; D = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)D + DescSize)) {
    UINT64 Start, Length, Ends, At;

    /* only memory this firmware says is ordinary RAM: anything else may not be there at all */
    if (D->Type != EfiConventionalMemory && D->Type != EfiLoaderData &&
        D->Type != EfiBootServicesData && D->Type != EfiBootServicesCode) {
      continue;
    }
    if (D->NumberOfPages < (SCAN_MOST / EFI_PAGE_SIZE)) {
      continue;       /* (the kernel blob lands in a region of tens of megabytes) */
    }
    Start  = D->PhysicalStart;
    Length = D->NumberOfPages * EFI_PAGE_SIZE;
    Ends   = Start + (Length < SCAN_MOST ? Length : SCAN_MOST);
    for (At = (Start + SCAN_STEP - 1) & ~(UINT64)(SCAN_STEP - 1); At + sizeof (PAYLOAD_HEADER) < Ends; At += SCAN_STEP) {
      if (LooksLikePayload (At)) {
        Found = At;
        break;
      }
    }
    if (Found != 0) {
      Say (L"XnupBoot: payload at %lx, found in %lx+%lx", Found, Start, Length);
      DEBUG ((DEBUG_ERROR, "XnupBoot: payload at %lx in %lx+%lx\n", Found, Start, Length));
    }
  }
  FreePool (Map);
  return Found;
}

/*
 * What the screen says when there is no console yet: a block of colour in the top-left corner, one per thing
 * this application got to. The framebuffer is where the bootloader put the picture it was showing
 * (cont_splash_region of the phone's tree, 0xB8000000: the same place the stripes at the start go), so this
 * works whether or not the firmware's console does.
 *
 *   white stripes (at the start)  this application ran
 *   red block                     no payload was found
 *   green block                   the payload was found
 *   yellow block                  the loader would not load
 *   cyan block                    the loader is being started
 */
STATIC VOID
Mark (
  IN UINT32  Colour
  )
{
  volatile UINT32  *Fb = (volatile UINT32 *)(UINTN)0xB8000000ULL;
  UINTN             X, Y;

  for (Y = 0; Y < 360; Y++) {
    for (X = 0; X < 540; X++) {
      Fb[Y * 1080 + X] = Colour;
    }
  }
}

#define MARK_RED     0x00FF0000u
#define MARK_GREEN   0x0000FF00u
#define MARK_YELLOW  0x00FFFF00u
#define MARK_CYAN    0x0000FFFFu

/* A copy that may overlap: forwards when it does not grow the addresses, backwards when it does. */
STATIC VOID
MoveOverlap (
  IN UINT8        *Dst,
  IN CONST UINT8  *Src,
  IN UINTN         Length
  )
{
  UINTN  I;

  if (Dst < Src || Dst >= Src + Length) {
    for (I = 0; I < Length; I++) {
      Dst[I] = Src[I];
    }
  } else {
    for (I = Length; I > 0; I--) {
      Dst[I - 1] = Src[I - 1];
    }
  }
}

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  UINT64          Where;
  PAYLOAD_HEADER  *Header;
  UINT8           *P, *End;
  CHAR8            Name[17];

  /* 最早期盲刷屏：不依赖任何驱动。看到条纹就说明本应用执行了 */
  {
    volatile UINT32  *Fb = (volatile UINT32 *)(UINTN)0xB8000000ULL;
    UINTN             I;

    for (I = 0; I < (1920u * 1080u); I += 4) {
      Fb[I] = ((I / 4) & 1) ? 0x00FF00FFu : 0x0000FFFFu;
    }
    for (I = 0; I < 1920u * 8u; I++) {
      Fb[I] = 0x00FFFFFFu;
    }
  }

  Say (L"XnupBoot: running; looking for the payload");

  Where = FindPayload ();
  if (Where == 0) {
    Mark (MARK_RED);
    Say (L"XnupBoot: no XNUP payload in any region the firmware calls memory");
    DEBUG ((DEBUG_ERROR, "XnupBoot: no payload found\n"));
    return EFI_NOT_FOUND;
  }
  Header = (PAYLOAD_HEADER *)(UINTN)Where;
  Mark (MARK_GREEN);

  /* (the loader reads the container at one address only: put it there, whichever address the bootloader chose) */
  if (Where != LOADER_PAYLOAD) {
    UINTN  Total = sizeof (PAYLOAD_HEADER) + Header->Size;

    MoveOverlap ((UINT8 *)(UINTN)LOADER_PAYLOAD, (CONST UINT8 *)(UINTN)Where, Total);
    Say (L"XnupBoot: payload moved from %lx to %lx", Where, LOADER_PAYLOAD);
    Where  = LOADER_PAYLOAD;
    Header = (PAYLOAD_HEADER *)(UINTN)Where;
    if (Header->Magic != PAYLOAD_MAGIC) {
      Say (L"XnupBoot: the move did not take");
      return EFI_DEVICE_ERROR;
    }
  }

  P   = (UINT8 *)(Header + 1);
  End = P + Header->Size;
  while (P + sizeof (PAYLOAD_ENTRY) <= End) {
    PAYLOAD_ENTRY  *Entry = (PAYLOAD_ENTRY *)P;
    UINT8          *Data  = P + sizeof (*Entry);

    if (Entry->Name[0] == 0) {
      break;
    }
    if ((UINT64)Entry->Size > (UINT64)(End - Data)) {
      Say (L"XnupBoot: an entry runs past the payload");
      return EFI_INVALID_PARAMETER;
    }
    CopyMem (Name, Entry->Name, 16);
    Name[16] = 0;
    Say (L"XnupBoot: entry '%a' size %x", Name, Entry->Size);
    DEBUG ((DEBUG_ERROR, "XnupBoot: entry '%a' size %x\n", Name, Entry->Size));
    if (NameIs (Entry->Name, "loader.efi")) {
      VOID        *Buffer;
      EFI_HANDLE  Loaded = NULL;
      EFI_STATUS  Status;

      Buffer = AllocatePool (Entry->Size);
      if (Buffer == NULL) {
        return EFI_OUT_OF_RESOURCES;
      }
      CopyMem (Buffer, Data, Entry->Size);
      Status = gBS->LoadImage (FALSE, ImageHandle, NULL, Buffer, Entry->Size, &Loaded);
      Say (L"XnupBoot: LoadImage %r", Status);
      DEBUG ((DEBUG_ERROR, "XnupBoot: LoadImage %r\n", Status));
      if (EFI_ERROR (Status)) {
        Mark (MARK_YELLOW);
        FreePool (Buffer);
        return Status;
      }
      Mark (MARK_CYAN);
      Status = gBS->StartImage (Loaded, NULL, NULL);
      Say (L"XnupBoot: loader returned %r", Status);
      DEBUG ((DEBUG_ERROR, "XnupBoot: loader returned %r\n", Status));
      return Status;
    }
    P = Data + Entry->Size;
    P += (16 - ((UINTN)P % 16)) % 16;
  }

  Say (L"XnupBoot: the payload carries no loader.efi");
  DEBUG ((DEBUG_ERROR, "XnupBoot: no loader.efi entry\n"));
  return EFI_NOT_FOUND;
}
