#!/usr/bin/env bash
# Run the synthetic Vulkan frames-in-flight test (R&C 8090-8093) on lavapipe.
set -euo pipefail
exec "$(dirname "${BASH_SOURCE[0]}")/run_rsx_rgba16f_test.sh" fif
