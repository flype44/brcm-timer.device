/*
    Copyright © 2026 Philippe Carpentier
    https://github.com/flype44

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#include <exec/types.h>
#include <exec/execbase.h>
#include <exec/devices.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <proto/devicetree.h>

#include <common/compiler.h>

#include "base.h"

extern const char deviceName[];
extern const char deviceIdString[];

/* exec.library has no NewList(): amiga.lib's, in place */
static void InitList(struct List *list)
{
    list->lh_Head = (struct Node *)&list->lh_Tail;
    list->lh_Tail = NULL;
    list->lh_TailPred = (struct Node *)&list->lh_Head;
}

/* Where the system timer is for the 68k, 0 when the device tree does not say. On a BCM2712 (Pi 5, CM5) Emu68 lists its windows in
   /emu68/bcm2712-mmio: "soc-vc7" is the block of the VideoCore peripherals, four cells: the address for the ARM (two cells), the
   address for the 68k, the size. Without that key (a BCM2837, a BCM2711) the block is where Emu68 always put it. */
static ULONG FindSystemTimer(struct ExecBase *SysBase)
{
    ULONG block = ST_VC_BASE;
    APTR DeviceTreeBase = OpenResource((CONST_STRPTR)"devicetree.resource");

    if (DeviceTreeBase != NULL)
    {
        APTR key = DT_OpenKey((CONST_STRPTR)"/emu68/bcm2712-mmio");

        if (key != NULL)
        {
            APTR prop = DT_FindProperty(key, (CONST_STRPTR)"soc-vc7");

            block = 0;
            if (prop != NULL && DT_GetPropLen(prop) >= 16)
            {
                block = ((const ULONG *)DT_GetPropValue(prop))[2];
            }

            DT_CloseKey(key);
        }
    }

    return block != 0 ? block + ST_OFFSET : 0;
}

/* Called once by InitResident(), with the base that MakeLibrary() has just made. The system time starts as the one of timer.device
   (a program that uses both devices sees the same time at first; the two clocks then drift apart slowly), at the counter value of
   now. Then the server of compare channel 1 (through interrupt.library where it knows the board; else SPI 97 through gic400.library
   on a BCM2711 and a BCM2712, line 33 through arm-intc.library on a BCM2837): without it (another board, or the interrupt in use), or without the address of the system timer, the device is not
   made, and OpenDevice() fails. */
struct BrcmTimerBase *BTIM_DevInit(
    REGARG(struct BrcmTimerBase *base, "d0"),
    REGARG(BPTR seglist, "a0"),
    REGARG(struct ExecBase *SysBase, "a6"))
{
    struct timerequest tr;
    struct timeval now;

    base->bt_Device.dd_Library.lib_Node.ln_Type = NT_DEVICE;
    base->bt_Device.dd_Library.lib_Node.ln_Pri = 0;
    base->bt_Device.dd_Library.lib_Node.ln_Name = (STRPTR)deviceName;
    base->bt_Device.dd_Library.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    base->bt_Device.dd_Library.lib_Version = BTIM_VERSION;
    base->bt_Device.dd_Library.lib_Revision = BTIM_REVISION;
    base->bt_Device.dd_Library.lib_IdString = (STRPTR)deviceIdString;

    base->bt_SysBase = SysBase;
    base->bt_SegList = seglist;

    now.tv_secs = 0;
    now.tv_micro = 0;

    for (ULONG i = 0; i < BTIM_UNITS; i++)
    {
        base->bt_Units[i].bu_Number = i;
    }

    tr.tr_node.io_Message.mn_Node.ln_Type = NT_REPLYMSG;
    tr.tr_node.io_Message.mn_ReplyPort = NULL;
    tr.tr_node.io_Message.mn_Length = sizeof(tr);
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)&tr, 0) == 0)
    {
        struct Device *TimerBase = tr.tr_node.io_Device;

        GetSysTime(&now);
        CloseDevice((struct IORequest *)&tr);
    }

    /* the queue first: setting the system time moves the waiting UNIT_WAITUNTIL requests (none yet) */
    InitList(&base->bt_Queue);

    base->bt_StBase = FindSystemTimer(SysBase);

    if (base->bt_StBase != 0)
    {
        BTIM_WriteSysTime(base, &now);
    }

    if (base->bt_StBase == 0 || !BTIM_StartTimer(base))
    {
        ULONG neg = base->bt_Device.dd_Library.lib_NegSize;
        ULONG pos = base->bt_Device.dd_Library.lib_PosSize;

        FreeMem((UBYTE *)base - neg, neg + pos);
        return NULL;
    }

    return base;
}
