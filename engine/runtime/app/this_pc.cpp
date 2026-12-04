// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/this_pc.h"

#include "os/display.h"

namespace app {

const PcEstimate& this_pc() {
  static const PcEstimate estimate = [] {
    const os::GraphicsCard card = os::graphics_card();
    const bool deck = os::steam_deck();
    return card.name.empty() && !deck ? PcEstimate{}
                                      : estimate_pc(card.name, card.dedicated_memory, card.integrated, deck);
  }();
  return estimate;
}

std::string adapt_to_this_pc(Settings* settings) { return adapt_to_pc(settings, this_pc()); }

}  // namespace app
