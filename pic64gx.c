/*
 * QEMU RISC-V Board Compatible with Microchip PIC64GX1000 SoC
 *
 * Copyright (c) 2025
 *
 * This board provides a minimal implementation of the PIC64GX1000 SoC with:
 * - 1x E51 monitor core (RV64IMAC)
 * - 5x U54 application cores (RV64GC)
 * - CLINT (Core Level Interruptor)
 * - PLIC (Platform Level Interrupt Controller)
 * - MMUARTs (Multi-Mode UART) - UART0 and UART1
 * - GEM (Gigabit Ethernet MAC Controllers) - GEM0 and GEM1
 * - DDR Memory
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

#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "hw/core/boards.h"
#include "hw/core/loader.h"
#include "hw/core/sysbus.h"
#include "chardev/char.h"
#include "hw/cpu/cluster.h"
#include "target/riscv/cpu.h"
#include "hw/misc/unimp.h"
#include "hw/riscv/boot.h"
#include "hw/riscv/riscv_hart.h"
#include "hw/riscv/pic64gx.h"
#include "hw/intc/riscv_aclint.h"
#include "hw/intc/sifive_plic.h"
#include "system/device_tree.h"
#include "system/system.h"

/*
 * Reset vector for the board
 * This is where the E51 monitor core will start execution
 */
#define RESET_VECTOR    0x20220000

/* GEM (Cadence Ethernet) revision */
#define GEM_REVISION    0x0107010c

/*
 * PIC64GX1000 Memory Map
 * Based on the datasheet specifications
 */
static const MemMapEntry pic64gx_memmap[] = {
    [PIC64GX_DEBUG] =       {        0x0,      0x1000 },
    [PIC64GX_E51_DTIM] =    {  0x1000000,      0x2000 },
    [PIC64GX_CLINT] =       {  0x2000000,     0x10000 },
    [PIC64GX_L2CC] =        {  0x2010000,      0x1000 },
    [PIC64GX_L2LIM] =       {  0x8000000,    0x200000 },
    [PIC64GX_PLIC] =        {  0xc000000,   0x4000000 },
    [PIC64GX_MMUART0] =     { 0x20100000,      0x1000 },
    [PIC64GX_MMUART1] =     { 0x20102000,      0x1000 },
    [PIC64GX_MMUART2] =     { 0x20104000,      0x1000 },
    [PIC64GX_MMUART3] =     { 0x20106000,      0x1000 },
    [PIC64GX_MMUART4] =     { 0x20108000,      0x1000 },
    [PIC64GX_GEM0] =        { 0x20110000,      0x2000 },
    [PIC64GX_GEM1] =        { 0x20112000,      0x2000 },
    [PIC64GX_DRAM] =        { 0x80000000,         0x0 },
};

static void pic64gx_soc_instance_init(Object *obj)
{
    PIC64GXState *s = PIC64GX(obj);

    /* Initialize E51 cluster (monitor core) */
    object_initialize_child(obj, "e-cluster", &s->e_cluster, TYPE_CPU_CLUSTER);
    qdev_prop_set_uint32(DEVICE(&s->e_cluster), "cluster-id", 0);

    object_initialize_child(OBJECT(&s->e_cluster), "e-cpus", &s->e_cpus,
                            TYPE_RISCV_HART_ARRAY);
    qdev_prop_set_uint32(DEVICE(&s->e_cpus), "num-harts", 1);
    qdev_prop_set_uint32(DEVICE(&s->e_cpus), "hartid-base", 0);
    qdev_prop_set_string(DEVICE(&s->e_cpus), "cpu-type",
                         TYPE_RISCV_CPU_SIFIVE_E51);
    qdev_prop_set_uint64(DEVICE(&s->e_cpus), "resetvec", RESET_VECTOR);

    /* Initialize U54 cluster (application cores) */
    object_initialize_child(obj, "u-cluster", &s->u_cluster, TYPE_CPU_CLUSTER);
    qdev_prop_set_uint32(DEVICE(&s->u_cluster), "cluster-id", 1);

    object_initialize_child(OBJECT(&s->u_cluster), "u-cpus", &s->u_cpus,
                            TYPE_RISCV_HART_ARRAY);
    qdev_prop_set_uint32(DEVICE(&s->u_cpus), "hartid-base", 1);
    qdev_prop_set_string(DEVICE(&s->u_cpus), "cpu-type",
                         TYPE_RISCV_CPU_SIFIVE_U54);
    qdev_prop_set_uint64(DEVICE(&s->u_cpus), "resetvec", RESET_VECTOR);

    /* Initialize Ethernet controllers */
    object_initialize_child(obj, "gem0", &s->gem0, TYPE_CADENCE_GEM);
    object_initialize_child(obj, "gem1", &s->gem1, TYPE_CADENCE_GEM);
}

static void pic64gx_soc_realize(DeviceState *dev, Error **errp)
{
    MachineState *ms = MACHINE(qdev_get_machine());
    PIC64GXBoardState *bms = PIC64GX_BOARD_MACHINE(ms);
    PIC64GXState *s = PIC64GX(dev);
    const MemMapEntry *memmap = pic64gx_memmap;
    MemoryRegion *system_memory = get_system_memory();
    MemoryRegion *e51_dtim_mem = g_new(MemoryRegion, 1);
    MemoryRegion *l2lim_mem = g_new(MemoryRegion, 1);
    char *plic_hart_config;
    int i;

    /* Realize CPU clusters */
    sysbus_realize(SYS_BUS_DEVICE(&s->e_cpus), &error_abort);
    qdev_prop_set_uint32(DEVICE(&s->u_cpus), "num-harts", ms->smp.cpus - 1);
    sysbus_realize(SYS_BUS_DEVICE(&s->u_cpus), &error_abort);
    
    /*
     * The cluster must be realized after the RISC-V hart array container,
     * as the container's CPU object is only created on realize, and the
     * CPU must exist and have been parented into the cluster before the
     * cluster is realized.
     */
    qdev_realize(DEVICE(&s->e_cluster), NULL, &error_abort);
    qdev_realize(DEVICE(&s->u_cluster), NULL, &error_abort);

    /* E51 DTIM (Tightly Integrated Memory) */
    memory_region_init_ram(e51_dtim_mem, NULL, "pic64gx.e51_dtim",
                           memmap[PIC64GX_E51_DTIM].size, &error_fatal);
    memory_region_add_subregion(system_memory,
                                memmap[PIC64GX_E51_DTIM].base,
                                e51_dtim_mem);

    /* CLINT (Core-Local Interruptor) */
    riscv_aclint_swi_create(memmap[PIC64GX_CLINT].base,
        0, ms->smp.cpus, false);
    riscv_aclint_mtimer_create(
        memmap[PIC64GX_CLINT].base + RISCV_ACLINT_SWI_SIZE,
        RISCV_ACLINT_DEFAULT_MTIMER_SIZE, 0, ms->smp.cpus,
        RISCV_ACLINT_DEFAULT_MTIMECMP, RISCV_ACLINT_DEFAULT_MTIME,
        bms->clint_timebase_freq, false);

    /* L2 Cache Controller - unimplemented for now */
    create_unimplemented_device("pic64gx.l2cc",
        memmap[PIC64GX_L2CC].base, memmap[PIC64GX_L2CC].size);

    /* L2-LIM (Loosely Integrated Memory) */
    memory_region_init_ram(l2lim_mem, NULL, "pic64gx.l2lim",
                           memmap[PIC64GX_L2LIM].size, &error_fatal);
    memory_region_add_subregion(system_memory,
                                memmap[PIC64GX_L2LIM].base,
                                l2lim_mem);

    /* Create PLIC hart topology configuration string */
    plic_hart_config = riscv_plic_hart_config_string(ms->smp.cpus);

    /* PLIC (Platform-Level Interrupt Controller) */
    s->plic = sifive_plic_create(memmap[PIC64GX_PLIC].base,
        plic_hart_config, ms->smp.cpus, 0,
        PIC64GX_PLIC_NUM_SOURCES,
        PIC64GX_PLIC_NUM_PRIORITIES,
        PIC64GX_PLIC_PRIORITY_BASE,
        PIC64GX_PLIC_PENDING_BASE,
        PIC64GX_PLIC_ENABLE_BASE,
        PIC64GX_PLIC_ENABLE_STRIDE,
        PIC64GX_PLIC_CONTEXT_BASE,
        PIC64GX_PLIC_CONTEXT_STRIDE,
        memmap[PIC64GX_PLIC].size);
    g_free(plic_hart_config);

    /* MMUARTs (Multi-Mode UARTs) - Create UART0 and UART1 for basic functionality */
    s->serial0 = mchp_pfsoc_mmuart_create(system_memory,
        memmap[PIC64GX_MMUART0].base,
        qdev_get_gpio_in(DEVICE(s->plic), PIC64GX_MMUART0_IRQ),
        serial_hd(0));
    
    s->serial1 = mchp_pfsoc_mmuart_create(system_memory,
        memmap[PIC64GX_MMUART1].base,
        qdev_get_gpio_in(DEVICE(s->plic), PIC64GX_MMUART1_IRQ),
        serial_hd(1));

    /* Additional UARTs as unimplemented for now */
    create_unimplemented_device("pic64gx.mmuart2",
        memmap[PIC64GX_MMUART2].base, memmap[PIC64GX_MMUART2].size);
    create_unimplemented_device("pic64gx.mmuart3",
        memmap[PIC64GX_MMUART3].base, memmap[PIC64GX_MMUART3].size);
    create_unimplemented_device("pic64gx.mmuart4",
        memmap[PIC64GX_MMUART4].base, memmap[PIC64GX_MMUART4].size);

    /* GEM0 (Gigabit Ethernet MAC) */
    qemu_configure_nic_device(DEVICE(&s->gem0), true, NULL);
    object_property_set_int(OBJECT(&s->gem0), "revision", GEM_REVISION, errp);
    object_property_set_int(OBJECT(&s->gem0), "phy-addr", 8, errp);
    object_property_set_bool(OBJECT(&s->gem0), "phy-connected", false, errp);
    object_property_set_bool(OBJECT(&s->gem0), "pcs-enabled", true, errp);

    sysbus_realize(SYS_BUS_DEVICE(&s->gem0), errp);
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->gem0), 0,
                    memmap[PIC64GX_GEM0].base);
    
    /* Connect all 7 GEM0 interrupts (management + queue interrupts) */
    for (i = 0; i < 7; i++) {
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->gem0), i,
            qdev_get_gpio_in(DEVICE(s->plic), PIC64GX_GEM0_IRQ + i));
    }

    /* GEM1 (Gigabit Ethernet MAC) */
    qemu_configure_nic_device(DEVICE(&s->gem1), true, NULL);
    object_property_set_int(OBJECT(&s->gem1), "revision", GEM_REVISION, errp);
    object_property_set_int(OBJECT(&s->gem1), "phy-addr", 9, errp);
    object_property_set_link(OBJECT(&s->gem1), "phy-consumer",
                             OBJECT(&s->gem0), errp);
    object_property_set_bool(OBJECT(&s->gem1), "pcs-enabled", true, errp);
    
    sysbus_realize(SYS_BUS_DEVICE(&s->gem1), errp);
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->gem1), 0,
                    memmap[PIC64GX_GEM1].base);
    
    /* Connect all 7 GEM1 interrupts */
    for (i = 0; i < 7; i++) {
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->gem1), i,
            qdev_get_gpio_in(DEVICE(s->plic), PIC64GX_GEM1_IRQ + i));
    }
}

static void pic64gx_soc_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = pic64gx_soc_realize;
    /* Reason: Uses serial_hds in realize function, thus can't be used twice */
    dc->user_creatable = false;
}

static const TypeInfo pic64gx_soc_type_info = {
    .name = TYPE_PIC64GX,
    .parent = TYPE_DEVICE,
    .instance_size = sizeof(PIC64GXState),
    .instance_init = pic64gx_soc_instance_init,
    .class_init = pic64gx_soc_class_init,
};

static void pic64gx_soc_register_types(void)
{
    type_register_static(&pic64gx_soc_type_info);
}

type_init(pic64gx_soc_register_types)

static void pic64gx_board_init(MachineState *machine)
{
    MachineClass *mc = MACHINE_GET_CLASS(machine);
    const MemMapEntry *memmap = pic64gx_memmap;
    PIC64GXBoardState *s = PIC64GX_BOARD_MACHINE(machine);
    MemoryRegion *system_memory = get_system_memory();
    hwaddr firmware_load_addr;
    const char *firmware_name;
    hwaddr firmware_end_addr;
    vaddr kernel_start_addr;
    uint64_t kernel_entry;
    uint64_t fdt_load_addr;
    RISCVBootInfo boot_info;

    /* Sanity check on RAM size */
    if (machine->ram_size < mc->default_ram_size) {
        char *sz = size_to_str(mc->default_ram_size);
        error_report("Invalid RAM size, should be at least %s", sz);
        g_free(sz);
        exit(EXIT_FAILURE);
    }

    /* Initialize SoC */
    object_initialize_child(OBJECT(machine), "soc", &s->soc,
                            TYPE_PIC64GX);
    qdev_realize(DEVICE(&s->soc), NULL, &error_fatal);

    /* Register RAM */
    memory_region_add_subregion(system_memory,
                                memmap[PIC64GX_DRAM].base,
                                machine->ram);

    /* Load firmware if specified */
    firmware_name = machine->firmware;
    firmware_load_addr = memmap[PIC64GX_DRAM].base;
    firmware_end_addr = firmware_load_addr;
    
    if (firmware_name) {
        char *filename = riscv_find_firmware(firmware_name, NULL);
        if (filename) {
            firmware_end_addr = riscv_load_firmware(filename,
                                                    &firmware_load_addr, NULL);
            g_free(filename);
        }
    }

    /* Load kernel if specified */
    riscv_boot_info_init(&boot_info, &s->soc.u_cpus);
    if (machine->kernel_filename) {
        kernel_start_addr = riscv_calc_kernel_start_addr(&boot_info,
                                                         firmware_end_addr);

        riscv_load_kernel(machine, &boot_info, kernel_start_addr,
                          true, NULL);
        kernel_entry = boot_info.image_low_addr;

        /* Compute FDT load address */
        fdt_load_addr = riscv_compute_fdt_addr(memmap[PIC64GX_DRAM].base,
                                               machine->ram_size,
                                               machine, &boot_info);
        
        /* Load device tree if specified */
        if (machine->dtb) {
            int fdt_size;
            machine->fdt = load_device_tree(machine->dtb, &fdt_size);
            if (!machine->fdt) {
                error_report("load_device_tree() failed");
                exit(1);
            }
            riscv_load_fdt(fdt_load_addr, machine->fdt);
        } else {
            /* Generate device tree dynamically */
            warn_report("No device tree provided, minimal boot environment");
            fdt_load_addr = 0;
        }

        hwaddr start_addr;
        if (firmware_name) {
            start_addr = firmware_load_addr;
        } else {
            start_addr = kernel_entry;
        }

        /* Setup reset vector for boot */
        riscv_setup_rom_reset_vec(machine, &s->soc.u_cpus, start_addr,
                                  memmap[PIC64GX_DRAM].base,
                                  0x1000,  /* ROM size */
                                  kernel_entry, fdt_load_addr);
    }
}

static void pic64gx_board_set_clint_timebase_freq(Object *obj,
                                                   Visitor *v,
                                                   const char *name,
                                                   void *opaque,
                                                   Error **errp)
{
    PIC64GXBoardState *s = PIC64GX_BOARD_MACHINE(obj);
    uint32_t value;

    if (!visit_type_uint32(v, name, &value, errp)) {
        return;
    }

    s->clint_timebase_freq = value;
}

static void pic64gx_board_get_clint_timebase_freq(Object *obj,
                                                   Visitor *v,
                                                   const char *name,
                                                   void *opaque,
                                                   Error **errp)
{
    PIC64GXBoardState *s = PIC64GX_BOARD_MACHINE(obj);
    uint32_t value = s->clint_timebase_freq;

    visit_type_uint32(v, name, &value, errp);
}

static void pic64gx_board_instance_init(Object *obj)
{
    PIC64GXBoardState *s = PIC64GX_BOARD_MACHINE(obj);
    
    /* Default CLINT timebase frequency: 1 MHz */
    s->clint_timebase_freq = 1000000;
}

static void pic64gx_board_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "Microchip PIC64GX1000 SoC";
    mc->init = pic64gx_board_init;
    mc->max_cpus = PIC64GX_MANAGEMENT_CPU_COUNT + PIC64GX_COMPUTE_CPU_COUNT;
    mc->min_cpus = PIC64GX_MANAGEMENT_CPU_COUNT + 1;
    mc->default_cpus = mc->min_cpus;
    mc->default_ram_id = "pic64gx.ram";
    mc->default_ram_size = 2 * GiB;

    object_class_property_add(oc, "clint-timebase-frequency", "uint32_t",
                              pic64gx_board_get_clint_timebase_freq,
                              pic64gx_board_set_clint_timebase_freq,
                              NULL, NULL);
    object_class_property_set_description(oc, "clint-timebase-frequency",
                                  "Set CLINT timebase frequency in Hz.");
}

static const TypeInfo pic64gx_board_machine_typeinfo = {
    .name       = MACHINE_TYPE_NAME("pic64gx"),
    .parent     = TYPE_MACHINE,
    .class_init = pic64gx_board_class_init,
    .instance_init = pic64gx_board_instance_init,
    .instance_size = sizeof(PIC64GXBoardState),
};

static void pic64gx_board_machine_init_register_types(void)
{
    type_register_static(&pic64gx_board_machine_typeinfo);
}

type_init(pic64gx_board_machine_init_register_types)
