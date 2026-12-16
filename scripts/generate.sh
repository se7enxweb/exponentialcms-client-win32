#!/usr/bin/env bash
# Generates include/exponential/exp_api.h and src/exp_api.c from schema/exponential-core.openapi.json
# (scripts/generate.py, Python 3 only).
set -euo pipefail
cd "$(dirname "$0")/.."
python3 scripts/generate.py schema/exponential-core.openapi.json include/exponential/exp_api.h src/exp_api.c
