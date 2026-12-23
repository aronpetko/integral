#include "accumulator.h"

namespace nnue {

void BucketCacheEntry::Reset() {
  psqt_perspectives[Color::kWhite].Reset();
  psqt_perspectives[Color::kBlack].Reset();
  piece_bbs = {};
  side_bbs = {};
}

void Accumulator::SetFromState(const BoardState& state) {
  head_idx_ = 0;
  stack_[head_idx_].previous_state = nullptr;
  for (const Color color : {Color::kBlack, Color::kWhite}) {
    auto& accumulator = stack_[head_idx_];
    accumulator.perspectives[color] = RefreshBucketCache(state, color, true);
    accumulator.updated[color] = true;
    accumulator.kings[color] = state.King(color).GetLsb();
  }
}

const PsqtPerspectiveAccumulator& Accumulator::RefreshBucketCache(
    const BoardState& state, Color perspective, bool reset) {
  const auto king_square = Square(state.King(perspective).GetLsb());
  const auto king_bucket = GetKingBucket(king_square, perspective);
  const auto mirrored = king_square.File() >= kFileE;

  auto& cached = input_bucket_cache_[mirrored][king_bucket];
  if (reset) {
    cached.Reset();
  }

  // Finny tables: rather than refreshing from zero pieces, diff against the
  // piece layout from the last update that landed in this bucket
  std::array<I16 const*, 32> adds;
  int num_adds = 0;
  std::array<I16 const*, 32> subs;
  int num_subs = 0;

  auto& psqt_perspective_accumulator = cached.psqt_perspectives[perspective];

  for (const Color color : {Color::kBlack, Color::kWhite}) {
    for (int piece = PieceType::kPawn; piece <= PieceType::kKing; piece++) {
      const BitBoard old_pieces = cached.piece_bbs[perspective][piece] &
                                  cached.side_bbs[perspective][color];
      const BitBoard new_pieces =
          state.piece_bbs[piece] & state.side_bbs[color];

      const BitBoard to_remove = ~new_pieces & old_pieces;
      for (Square square : to_remove) {
        subs[num_subs++] = psqt_perspective_accumulator.GetFeaturePointer(
            square,
            king_square,
            static_cast<PieceType>(piece),
            color,
            perspective);
      }

      const BitBoard to_add = new_pieces & ~old_pieces;
      for (Square square : to_add) {
        adds[num_adds++] = psqt_perspective_accumulator.GetFeaturePointer(
            square,
            king_square,
            static_cast<PieceType>(piece),
            color,
            perspective);
      }
    }
  }

  psqt_perspective_accumulator.ApplyDeltas(psqt_perspective_accumulator,
                                           adds.data(),
                                           num_adds,
                                           subs.data(),
                                           num_subs);

  cached.side_bbs[perspective] = state.side_bbs;
  cached.piece_bbs[perspective] = state.piece_bbs;

  return psqt_perspective_accumulator;
}

void Accumulator::PushChanges(const BoardState& previous_state,
                              PsqtAccumulatorChange& psqt_change) {
  IncrementHead();

  auto& entry = stack_[head_idx_];
  entry.psqt_change = psqt_change;
  entry.updated[Color::kBlack] = false;
  entry.updated[Color::kWhite] = false;
  entry.previous_state = &previous_state;

  // Update king positions if necessary
  if (psqt_change.sub_0.piece == PieceType::kKing) {
    entry.kings[psqt_change.sub_0.color] = psqt_change.add_0.square;
  } else {
    entry.kings[psqt_change.sub_0.color] =
        stack_[head_idx_ - 1].kings[psqt_change.sub_0.color];
  }
  // The opponent's king doesn't move, so we can copy it from the previous entry
  entry.kings[FlipColor(psqt_change.sub_0.color)] =
      stack_[head_idx_ - 1].kings[FlipColor(psqt_change.sub_0.color)];
}

void Accumulator::ApplyChanges(const BoardState& current_state) {
  for (const Color perspective : {Color::kWhite, Color::kBlack}) {
    // Find the most recent up-to-date accumulator for this perspective
    int iter = head_idx_;
    while (!stack_[iter].updated[perspective]) {
      --iter;
    }

    for (; iter != head_idx_; ++iter) {
      const int dirty_idx = iter + 1;
      auto& dirty_accumulator = stack_[dirty_idx];
      const auto& clean_accumulator = stack_[iter];

      const auto dirty_king = dirty_accumulator.kings[perspective];
      if (NeedRefresh(
              perspective, clean_accumulator.kings[perspective], dirty_king)) {
        // Entries only store the state their move was made from, so the
        // placement after a move is read off the entry above it, or the live
        // board state at the head of the stack
        const BoardState& dirty_state =
            dirty_idx == head_idx_ ? current_state
                                   : *stack_[dirty_idx + 1].previous_state;
        dirty_accumulator.perspectives[perspective] =
            RefreshBucketCache(dirty_state, perspective);
      } else {
        dirty_accumulator.perspectives[perspective].ApplyChange(
            clean_accumulator.perspectives[perspective],
            dirty_accumulator.psqt_change,
            perspective,
            dirty_king);
      }

      // Mark the accumulator as having been updated
      dirty_accumulator.updated[perspective] = true;
    }
  }
}

bool Accumulator::NeedRefresh(Color perspective,
                              Square old_king,
                              Square new_king) const {
  // Crossing the E-file mirrors the board
  if ((old_king.File() >= kFileE) != (new_king.File() >= kFileE)) {
    return true;
  }
  return GetKingBucket(old_king, perspective) !=
         GetKingBucket(new_king, perspective);
}

void Accumulator::IncrementHead() {
  if (++head_idx_ == stack_.size()) {
    stack_.emplace_back();
  }
}

int Accumulator::GetOutputBucket(const BoardState& state) const {
  return std::min((state.Occupied().PopCount() - 2) / kBucketDivisor,
                  static_cast<int>(arch::kOutputBucketCount - 1));
}

int Accumulator::GetKingBucket(Square king_square, Color king_color) const {
  return kKingBucketMap[king_square ^ (0b111000 * king_color)];
}

}  // namespace nnue
