// Layer 4 Screen Profile / Resolution Layout contract.
// All pixel coordinates, typography metrics, and color placements live behind
// this single entry point so boards sharing a resolution share 100% of layout code.
#pragma once

#include "ui_gfx.h"
#include "ui_presenter.h"
#include <stdint.h>

void ui_layout_render_band(const ui_vm_t *vm, ui_gfx_t *g, uint32_t now_ms);
