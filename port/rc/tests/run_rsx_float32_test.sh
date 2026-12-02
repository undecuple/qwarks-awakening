#!/usr/bin/env bash
# Run the synthetic X32 and RGBA32F Vulkan draw-engine tests.
set -euo pipefail
exec "$(dirname "${BASH_SOURCE[0]}")/run_rsx_rgba16f_test.sh" float32
