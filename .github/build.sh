#!/usr/bin/env bash
set -eu

docker run --rm -v "$PWD:/project" -w /project -e IDF_GIT_SAFE_DIR=/project \
  espressif/idf:v6.1.1@sha256:2b4f966c37eaedc19542b0637a5f850b2eff9478d8e858192aa0073d92c2dc91 "$@"
git diff --exit-code HEAD -- dependencies.lock
