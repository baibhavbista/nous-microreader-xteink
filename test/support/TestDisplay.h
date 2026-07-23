#pragma once

#include "nous/display/DrawBuffer.h"

// Minimal IDisplay for tests that only need to construct a DrawBuffer (e.g. to
// pass one to BookIndex::build_index for its progress callback). Refreshes are
// no-ops — nothing here renders.
class TestDisplay final : public microreader::IDisplay {
 public:
  void full_refresh(const uint8_t*, microreader::RefreshMode, bool) override {}
  void partial_refresh(const uint8_t*, const uint8_t*) override {}
};
