#!/bin/sh -e
# Build SpeedyXml and run the test suite.
# All CI logic lives here (callable locally); .github/workflows/ci.yml is only a thin trigger.
#
# Environment:
#   CXX          compiler to use (default: system c++)
#   BUILD_DIR    cmake build directory (default: build_ci)
#   EXTRA_FLAGS  extra compile+link flags, e.g. "-fsanitize=address,undefined"

BUILD_DIR="${BUILD_DIR:-build_ci}"

cmake -S . -B "$BUILD_DIR" \
	-DCMAKE_BUILD_TYPE=Release \
	${CXX:+-DCMAKE_CXX_COMPILER="$CXX"} \
	${EXTRA_FLAGS:+-DCMAKE_CXX_FLAGS="$EXTRA_FLAGS"} \
	${EXTRA_FLAGS:+-DCMAKE_EXE_LINKER_FLAGS="$EXTRA_FLAGS"}
cmake --build "$BUILD_DIR" -j "$(nproc)"

"$BUILD_DIR/tests/run_tests"
