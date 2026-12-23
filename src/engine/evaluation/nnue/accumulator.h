#ifndef INTEGRAL_ACCUMULATOR_H
#define INTEGRAL_ACCUMULATOR_H

#include "perspective_accumulator.h"
#include "psqt_accumulator.h"

namespace nnue {

struct AccumulatorEntry {
  alignas(simd::kAlignment)
      std::array<PsqtPerspectiveAccumulator, 2> perspectives;
  PsqtAccumulatorChange psqt_change;
  std::array<Square, 2> kings;
  std::array<bool, 2> updated;
  // The board state this entry's move was made from
  const BoardState* previous_state;
};

struct BucketCacheEntry {
  alignas(simd::kAlignment)
      std::array<PsqtPerspectiveAccumulator, 2> psqt_perspectives;
  MultiArray<BitBoard, 2, kNumPieceTypes> piece_bbs{};
  MultiArray<BitBoard, 2, kNumColors> side_bbs{};

  BucketCacheEntry() {
    Reset();
  }

  void Reset();
};

class Accumulator {
 public:
  Accumulator() : head_idx_(0) {
    stack_.resize(512);
  }

  void SetFromState(const BoardState& state);
  const PsqtPerspectiveAccumulator& RefreshBucketCache(const BoardState& state,
                                                       Color perspective,
                                                       bool reset = false);

  void PushChanges(const BoardState& previous_state,
                   PsqtAccumulatorChange& psqt_change);
  void ApplyChanges(const BoardState& current_state);

  [[nodiscard]] bool NeedRefresh(Color perspective,
                                 Square old_king,
                                 Square new_king) const;

  void IncrementHead();
  void UndoMove() {
    --head_idx_;
  }

  [[nodiscard]] int GetOutputBucket(const BoardState& state) const;

  [[nodiscard]] const PsqtPerspectiveAccumulator& operator[](
      int perspective) const {
    return stack_[head_idx_].perspectives[perspective];
  }

 private:
  [[nodiscard]] int GetKingBucket(Square king_square, Color king_color) const;

  int head_idx_;
  std::vector<AccumulatorEntry> stack_;
  // Finny tables: [mirrored][king bucket].
  MultiArray<BucketCacheEntry, 2, arch::kInputBucketCount> input_bucket_cache_;
};

}  // namespace nnue

#endif  // INTEGRAL_ACCUMULATOR_H