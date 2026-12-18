/*
  Berry SPI module - atomic transactions on the configured Tasmota SPI bus

  SPDX-FileCopyrightText: 2026 Tasmota contributors
  SPDX-License-Identifier: GPL-3.0-only
*/
#include "be_constobj.h"

#if defined(USE_BERRY_SPI) && defined(USE_SPI)
extern int b_spi_init(bvm *vm);
extern int b_spi_close(bvm *vm);
extern int b_spi_transfer(bvm *vm);

#include "be_fixed_be_class_spi_device.h"
#include "be_fixed_spi.h"

/* @const_object_info_begin
class be_class_spi_device (scope: global, name: device) {
    .p, var
    init, func(b_spi_init)
    close, func(b_spi_close)
    transfer, func(b_spi_transfer)
}
module spi (scope: global) {
    device, class(be_class_spi_device)
}
@const_object_info_end */
#endif
