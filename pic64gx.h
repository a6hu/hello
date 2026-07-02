/*
 * Microchip PIC64GX1000 SoC machine interface
 *
 * Copyright (c) 2025
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms and conditions of the GNU General Public License,
 * version 2 or later, as published by the Free Software Foundation.
 *
 * This program is distributed in the hope it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef HW_PIC64GX_H
#define HW_PIC64GX_H

#include "hw/core/boards.h"
#include "hw/char/mchp_pfsoc_mmuart.h"
#include "hw/cpu/cluster.h"
#include "hw/net/cadence_gem.h"
#include "hw/riscv/riscv_hart.h"

typedef struct PIC64GXState {
    /*< private >*/
    DeviceState parent_obj;

    /*< public >*/
    CPUClusterState e_cluster;
    CPUClusterState u_cluster;
    RISCVHartArrayState e_cpus;
    RISCVHartArrayState u_cpus;
    DeviceState *plic;
    MchpPfSoCMMUartState *serial0;
    MchpPfSoCMMUartState *serial1;
    CadenceGEMState gem0;
    CadenceGEMState gem1;
} PIC64GXState;

#define TYPE_PIC64GX    "microchip.pic64gx"
#define PIC64GX(obj) \
    OBJECT_CHECK(PIC64GXState, (obj), TYPE_PIC64GX)

typedef struct PIC64GXBoardState {
    /*< private >*/
    MachineState parent_obj;

    /*< public >*/
    uint32_t clint_timebase_freq;
    PIC64GXState soc;
} PIC64GXBoardState;

#define TYPE_PIC64GX_BOARD_MACHINE \
    MACHINE_TYPE_NAME("pic64gx")
#define PIC64GX_BOARD_MACHINE(obj) \
    OBJECT_CHECK(PIC64GXBoardState, (obj), \
                 TYPE_PIC64GX_BOARD_MACHINE)

/*
 * PIC64GX1000 Memory Map
 * Based on datasheet memory map (Section 3)
 */
enum {
    PIC64GX_DEBUG,
    PIC64GX_E51_DTIM,
    PIC64GX_CLINT,
    PIC64GX_L2CC,
    PIC64GX_L2LIM,
    PIC64GX_PLIC,
    PIC64GX_MMUART0,
    PIC64GX_MMUART1,
    PIC64GX_MMUART2,
    PIC64GX_MMUART3,
    PIC64GX_MMUART4,
    PIC64GX_GEM0,
    PIC64GX_GEM1,
    PIC64GX_DRAM
};

/*
 * PIC64GX1000 Interrupt Map
 * Based on datasheet PLIC interrupt sources
 */
enum {
    PIC64GX_GEM0_IRQ = 64,
    PIC64GX_GEM0_IRQ1 = 65,
    PIC64GX_GEM0_IRQ2 = 66,
    PIC64GX_GEM0_IRQ3 = 67,
    PIC64GX_GEM0_IRQ4 = 68,
    PIC64GX_GEM0_IRQ5 = 69,
    PIC64GX_GEM0_IRQ6 = 70,
    PIC64GX_GEM1_IRQ = 71,
    PIC64GX_GEM1_IRQ1 = 72,
    PIC64GX_GEM1_IRQ2 = 73,
    PIC64GX_GEM1_IRQ3 = 74,
    PIC64GX_GEM1_IRQ4 = 75,
    PIC64GX_GEM1_IRQ5 = 76,
    PIC64GX_GEM1_IRQ6 = 77,
    PIC64GX_MMUART0_IRQ = 90,
    PIC64GX_MMUART1_IRQ = 91,
    PIC64GX_MMUART2_IRQ = 92,
    PIC64GX_MMUART3_IRQ = 93,
    PIC64GX_MMUART4_IRQ = 94,
};

/*
 * CPU configuration
 * 1x E51 monitor core + 5x U54 application cores
 */
#define PIC64GX_MANAGEMENT_CPU_COUNT    1
#define PIC64GX_COMPUTE_CPU_COUNT       5

/*
 * PLIC configuration
 * 186 interrupt sources, 7 priority levels
 */
#define PIC64GX_PLIC_NUM_SOURCES        186
#define PIC64GX_PLIC_NUM_PRIORITIES     7
#define PIC64GX_PLIC_PRIORITY_BASE      0x00
#define PIC64GX_PLIC_PENDING_BASE       0x1000
#define PIC64GX_PLIC_ENABLE_BASE        0x2000
#define PIC64GX_PLIC_ENABLE_STRIDE      0x80
#define PIC64GX_PLIC_CONTEXT_BASE       0x200000
#define PIC64GX_PLIC_CONTEXT_STRIDE     0x1000

#endif /* HW_PIC64GX_H */
