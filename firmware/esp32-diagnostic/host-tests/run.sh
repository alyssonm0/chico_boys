#!/usr/bin/env sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for profile in telemetry minimum centered aux; do
  actuation=0
  centered=0
  aux=0
  case "$profile" in
    minimum) actuation=1 ;;
    centered) actuation=1; centered=1 ;;
    aux) actuation=1; aux=1 ;;
  esac
  c++ -std=c++11 -Wall -Wextra -Werror -Wno-address-of-packed-member \
    -DROVERLAB_ENABLE_ACTUATION="$actuation" -DROVERLAB_CENTERED_THROTTLE="$centered" \
    -DROVERLAB_AUX_DRIVE="$aux" \
    -I"$root/host-tests" -I"$root/src" -isystem "$root/lib/MAVLink/src" \
    "$root/host-tests/mavlink_test.cpp" "$root/src/vehicle_integration.cpp" -o "$tmp/mavlink-test"
  if [ "$profile" = telemetry ]; then
    "$tmp/mavlink-test" 10 1
  else
    "$tmp/mavlink-test" 10 1  # rover, Manual
    "$tmp/mavlink-test" 2 7   # quad, Stabilized
    "$tmp/mavlink-test" 1 4   # asa fixa, Auto
  fi
done
