/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  Canonical single-chip TEF6686 patch data wrapper.
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include "tef6686_patch_data.h"

/* Include the exact canonical raw factory patch payloads directly from
 * components/tef6686/ (no redundant 24-byte I2C frame headers, zero drift). */
#if TEF_CHIP_V205
#include "tef6686_patch_v205.h"
const uint8_t *const tef_factory_patch_bytes = PatchByteValues205;
const size_t tef_factory_patch_size = sizeof(PatchByteValues205);
const uint8_t *const tef_factory_lut_bytes = LutByteValues205;
const size_t tef_factory_lut_size = sizeof(LutByteValues205);
#else
#include "tef6686_patch_v102.h"
const uint8_t *const tef_factory_patch_bytes = PatchByteValues102;
const size_t tef_factory_patch_size = sizeof(PatchByteValues102);
const uint8_t *const tef_factory_lut_bytes = LutByteValues102;
const size_t tef_factory_lut_size = sizeof(LutByteValues102);
#endif

/* Generated verbatim from components/tef6686/tef6686_patch.c and
 * components/tef6686/tef6686_iq_patch.c via verify_patches.py. */
#include "tef6686_patch_overlays.h"
