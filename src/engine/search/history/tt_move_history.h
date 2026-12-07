#ifndef INTEGRAL_TT_MOVE_HISTORY_H
#define INTEGRAL_TT_MOVE_HISTORY_H

#include "bonus.h"

namespace search::history {

TUNABLE(kTTMoveHistBonus, 809, 200, 1600, false);
TUNABLE(kTTMoveHistMalus, 865, 200, 1600, false);

class TTMoveHistory {
 public:
  TTMoveHistory() : score_(0) {}

  void Clear() {
    score_ = 0;
  }

  void Update(bool tt_move_was_best) {
    const I16 bonus = tt_move_was_best ? kTTMoveHistBonus : -kTTMoveHistMalus;
    score_ += ScaleBonus(score_, bonus);
  }

  [[nodiscard]] int GetScore() const {
    return score_;
  }

 private:
  I16 score_;
};

}  // namespace search::history

#endif  // INTEGRAL_TT_MOVE_HISTORY_H
