#ifndef INTEGRAL_HISTORY_H
#define INTEGRAL_HISTORY_H

#include "../../../chess/board.h"
#include "capture_history.h"
#include "continuation_history.h"
#include "correction_history.h"
#include "pawn_history.h"
#include "quiet_history.h"
#include "tt_move_history.h"

namespace search::history {

TUNABLE(kQuietHistoryWeight, 1076, 0, 2048, false);
TUNABLE(kFirstContinuationHistoryWeight, 1321, 0, 2048, false);
TUNABLE(kSecondContinuationHistoryWeight, 1110, 0, 2048, false);
TUNABLE(kFourthContinuationHistoryWeight, 1009, 0, 2048, false);
TUNABLE(kPawnHistoryWeight, 1089, 0, 2048, false);

constexpr int kHistoryWeightScale = 1024;

class History {
 public:
  History() {
    Initialize();
  }

  void Initialize() {
    quiet_history = std::make_unique<QuietHistory>();
    continuation_history = std::make_unique<ContinuationHistory>();
    capture_history = std::make_unique<CaptureHistory>();
    pawn_history = std::make_unique<PawnHistory>();
    tt_move_history = std::make_unique<TTMoveHistory>();
  }

  // Correction history is shared between threads, so it's owned and cleared
  // by the main Searcher instance
  void Clear() {
    quiet_history->Clear();
    continuation_history->Clear();
    capture_history->Clear();
    pawn_history->Clear();
    tt_move_history->Clear();
  }

  // Updates every history table that scores quiet moves
  void UpdateQuietScore(const BoardState &state, StackEntry *stack, Move move,
                        int bonus) {
    quiet_history->Update(state.turn, move, stack->threats, bonus);
    pawn_history->Update(state, move, bonus);
    const int quiet = quiet_history->GetScore(state, move, stack->threats);
    continuation_history->Update(state, move, bonus, stack, quiet);
  }

  [[nodiscard]] I32 GetMoveScore(const BoardState &state,
                                 Move move,
                                 StackEntry *stack) {
    return move.IsCapture(state) ? GetCaptureMoveScore(state, move)
                                 : GetQuietMoveScore(state, move, stack);
  }

  [[nodiscard]] I32 GetQuietMoveScore(const BoardState &state,
                                      Move move,
                                      StackEntry *stack) const {
    I32 move_score = 0;
    move_score += quiet_history->GetScore(state, move, stack->threats) *
                  kQuietHistoryWeight;
    move_score += continuation_history->GetScore(state, move, stack - 1) *
                  kFirstContinuationHistoryWeight;
    move_score += continuation_history->GetScore(state, move, stack - 2) *
                  kSecondContinuationHistoryWeight;
    move_score += continuation_history->GetScore(state, move, stack - 4) *
                  kFourthContinuationHistoryWeight;
    move_score += pawn_history->GetScore(state, move) * kPawnHistoryWeight;

    return move_score / kHistoryWeightScale;
  }

  [[nodiscard]] I32 GetCaptureMoveScore(const BoardState &state,
                                        Move move) const {
    return capture_history->GetScore(state, move);
  }

 public:
  std::unique_ptr<QuietHistory> quiet_history;
  std::unique_ptr<CaptureHistory> capture_history;
  std::unique_ptr<PawnHistory> pawn_history;
  std::unique_ptr<ContinuationHistory> continuation_history;
  std::unique_ptr<TTMoveHistory> tt_move_history;
  // Shared between all search threads
  CorrectionHistory *correction_history = nullptr;
};

}  // namespace search::history

#endif  // INTEGRAL_HISTORY_H
