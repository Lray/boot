/* Copyright 2019 Cypress Semiconductor Corporation
 *
 * Copyright (c) 2018 Open Source Foundries Limited
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef MCUBOOT_CONFIG_H
#define MCUBOOT_CONFIG_H

#define MCUBOOT_HAVE_LOGGING 1

#define MCUBOOT_DIRECT_XIP 1
#define MCUBOOT_DIRECT_XIP_REVERT 1
#define MCUBOOT_BOOT_MAX_ALIGN 16

#define MCUBOOT_SIGN_EC256 1
#define MCUBOOT_USE_TINYCRYPT 1
#define MCUBOOT_ECDSA_BACKEND_TINYCRYPT 1

#endif /* MCUBOOT_CONFIG_H */
