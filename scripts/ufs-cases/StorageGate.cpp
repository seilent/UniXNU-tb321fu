// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "SourceStorageGate.h"

static SourceStorageStart gate (const SourceStorageArguments &arguments)
{
  const char *why = nullptr;
  SourceStorageStart start = source_storage_gate (arguments, &why);
  assert ((start == SourceStorageStart::Refuse) == (why != nullptr));
  return start;
}

static SourceStorageArguments probe (unsigned value)
{
  SourceStorageArguments arguments = {};
  arguments.probe = true;
  arguments.probeValue = value;
  return arguments;
}

static SourceStorageArguments root (unsigned rootValue, unsigned storageValue)
{
  SourceStorageArguments arguments = {};
  arguments.root = arguments.storage = true;
  arguments.rootValue = rootValue;
  arguments.storageValue = storageValue;
  return arguments;
}

int main ()
{
  SourceStorageArguments arguments = {};
  assert (gate (arguments) == SourceStorageStart::Off);
  arguments.wifi = arguments.dpu = arguments.scanout = true;
  assert (gate (arguments) == SourceStorageStart::Off);
  for (unsigned value : {2U, 7U, 10U, 11U}) assert (gate (probe (value)) == SourceStorageStart::Probe);
  for (unsigned value : {0U, 1U, 3U, 4U, 5U, 6U, 8U, 9U, 12U, 13U, 14U, 15U, 100U})
    assert (gate (probe (value)) == SourceStorageStart::Refuse);
  assert (gate (root (1, 1)) == SourceStorageStart::Root);
  for (auto pair : {root (0, 1), root (1, 0), root (2, 1), root (1, 2)})
    assert (gate (pair) == SourceStorageStart::Refuse);
  arguments = {};
  arguments.root = true;
  arguments.rootValue = 1;
  assert (gate (arguments) == SourceStorageStart::Refuse);
  arguments = {};
  arguments.storage = true;
  arguments.storageValue = 1;
  assert (gate (arguments) == SourceStorageStart::Refuse);
  for (unsigned value : {2U, 10U}) {
    arguments = probe (value);
    arguments.root = true;
    arguments.rootValue = 1;
    assert (gate (arguments) == SourceStorageStart::Refuse);
    arguments = probe (value);
    arguments.storage = true;
    arguments.storageValue = 1;
    assert (gate (arguments) == SourceStorageStart::Refuse);
  }
  for (unsigned flag = 0; flag < 3; ++flag) {
    for (SourceStorageArguments base : {probe (2), probe (7), root (1, 1)}) {
      (flag == 0 ? base.wifi : flag == 1 ? base.dpu : base.scanout) = true;
      assert (gate (base) == SourceStorageStart::Refuse);
    }
  }
  puts ("PASS: source storage gate: probes 2, 7, 10 and 11 alone, the root pair alone, every other value and "
        "sheng-wifi, sheng-dpu and sheng-dpu-scanout refused");
}
