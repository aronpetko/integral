#include "threat_accumulator.h"

#include <bit>

#include "fmt/color.h"
#include "pawn_pair/pawn_pair_features.h"
#include "threats/geometry/geometry.h"
#include "threats/threat_features.h"

namespace nnue {
namespace {

[[nodiscard]] BitBoard ValidVictims(const BoardState& state,
                                    PieceType attacker) {
  switch (attacker) {
    case PieceType::kPawn:
      return state.Knights() | state.Rooks();
    case PieceType::kBishop:
    case PieceType::kRook:
      return state.Pawns() | state.Knights() | state.Bishops() | state.Rooks();
    case PieceType::kKnight:
    case PieceType::kQueen:
      return state.KinglessOccupied();
    default:
      return 0;
  }
}

[[nodiscard]] constexpr bool HasThreatFeatures(PieceType attacker,
                                               PieceType victim) {
  return threats::kPieceTypeTargetMap[attacker][victim] != -1;
}

}  // namespace

template <bool kAddChange>
void ThreatAccumulatorChange::PushChangeInfo(ThreatChangeInfo info) {
  if constexpr (kAddChange) {
    threat_adds.Push(info);
  } else {
    threat_subs.Push(info);
  }
}

template <bool kAddChange>
void ThreatAccumulatorChange::PushChangeInfo(PawnPairChangeInfo info) {
  if constexpr (kAddChange) {
    pawn_pair_adds.Push(info);
  } else {
    pawn_pair_subs.Push(info);
  }
}

template <bool kPutPiece,
          ThreatAccumulatorChange::ThreatDirection kThreatDirection>
void ThreatAccumulatorChange::PushFocusThreats(
    // List of square indexes
    geometry::Vector squares,
    // List of piece on those squares as indexed by squares
    geometry::Vector pieces,
    // The bitset of threats
    geometry::BitRays br,
    // Piece on the focus square
    Piece focus_piece,
    // The focus square
    Square focus_square) {
#if BUILD_HAS_AVX512VBMI
  static_assert(sizeof(ThreatChangeInfo) == sizeof(U32));
  assert(std::popcount(br) <= 8);

  if (!br) return;

  const auto compress = [br](geometry::Vector v) {
    return std::bit_cast<simd::Vector<U32, 8>>(
        _mm256_cvtepu8_epi32(_mm512_castsi512_si128(
            _mm512_maskz_compress_epi8(br, std::bit_cast<__m512i>(v)))));
  };

  const auto non_focus_squares = compress(squares);
  const auto non_focus_pieces = compress(pieces);
  const auto focus_squares = simd::Set<U32, 8>(focus_square);
  const auto focus_pieces = simd::Set<U32, 8>(focus_piece);

  // Incoming: threat is from non-focus to focus
  // Outgoing: threat is from focus to non-focus
  const auto to_write = kThreatDirection == ThreatDirection::Incoming
                          ? (non_focus_squares << 24 | focus_squares << 16 |
                             non_focus_pieces << 4 | focus_pieces)
                          : (focus_squares << 24 | non_focus_squares << 16 |
                             focus_pieces << 4 | non_focus_pieces);

  (kPutPiece ? threat_adds : threat_subs)
      .UnsafeWrite([&](ThreatChangeInfo* ptr) {
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(ptr),
                            std::bit_cast<__m256i>(to_write));
        return std::popcount(br);
      });
#else
  for (; br != 0; br &= br - 1) {
    const int index = std::countr_zero(br);

    switch (kThreatDirection) {
      case ThreatDirection::Incoming:
        PushChangeInfo<kPutPiece>(
            ThreatChangeInfo{squares[index],
                             focus_square,
                             static_cast<Piece>(pieces[index]),
                             focus_piece});
        break;
      case ThreatDirection::Outgoing:
        PushChangeInfo<kPutPiece>(
            ThreatChangeInfo{focus_square,
                             squares[index],
                             focus_piece,
                             static_cast<Piece>(pieces[index])});
        break;
    }
  }
#endif
}

template void ThreatAccumulatorChange::
    PushFocusThreats<false, ThreatAccumulatorChange::ThreatDirection::Outgoing>(
        geometry::Vector squares,
        geometry::Vector pieces,
        geometry::BitRays br,
        Piece colored_piece,
        Square focus_square);
template void ThreatAccumulatorChange::
    PushFocusThreats<false, ThreatAccumulatorChange::ThreatDirection::Incoming>(
        geometry::Vector squares,
        geometry::Vector pieces,
        geometry::BitRays br,
        Piece colored_piece,
        Square focus_square);
template void ThreatAccumulatorChange::
    PushFocusThreats<true, ThreatAccumulatorChange::ThreatDirection::Outgoing>(
        geometry::Vector squares,
        geometry::Vector pieces,
        geometry::BitRays br,
        Piece colored_piece,
        Square focus_square);
template void ThreatAccumulatorChange::
    PushFocusThreats<true, ThreatAccumulatorChange::ThreatDirection::Incoming>(
        geometry::Vector squares,
        geometry::Vector pieces,
        geometry::BitRays br,
        Piece colored_piece,
        Square focus_square);

template <bool kAddChange>
void ThreatAccumulatorChange::PushDiscoveredThreats(
    // List of square indexes
    geometry::Vector squares,
    // List of piece on those squares as indexed by squares
    geometry::Vector pieces,
    // The bitset of sliders
    geometry::BitRays sliders,
    // The bitset of victims
    geometry::BitRays victims) {
#if BUILD_HAS_AVX512VBMI
  static_assert(sizeof(ThreatChangeInfo) == sizeof(U32));
  assert(std::popcount(sliders) == std::popcount(victims) &&
         std::popcount(sliders) <= 8);

  if (!sliders) return;

  const auto flip = [](geometry::Vector v_) {
    const auto v = std::bit_cast<__m512i>(v_);
    return std::bit_cast<geometry::Vector>(
        _mm512_shuffle_i64x2(v, v, 0b01001110));
  };

  const auto compress = [](U64 m, geometry::Vector v) {
    return std::bit_cast<simd::Vector<U32, 8>>(
        _mm256_cvtepu8_epi32(_mm512_castsi512_si128(
            _mm512_maskz_compress_epi8(m, std::bit_cast<__m512i>(v)))));
  };

  const auto slider_squares = compress(sliders, squares);
  const auto slider_pieces = compress(sliders, pieces);
  const auto victim_squares = compress(victims, flip(squares));
  const auto victim_pieces = compress(victims, flip(pieces));

  const auto to_write = slider_squares << 24 | victim_squares << 16 |
                        slider_pieces << 4 | victim_pieces;

  (kAddChange ? threat_adds : threat_subs)
      .UnsafeWrite([&](ThreatChangeInfo* ptr) {
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(ptr),
                            std::bit_cast<__m256i>(to_write));
        return std::popcount(sliders);
      });
#else
  for (; sliders && victims; sliders &= sliders - 1, victims &= victims - 1) {
    const int slider_index = std::countr_zero(sliders);
    const int victim_index = (std::countr_zero(victims) + 32) % 64;

    PushChangeInfo<kAddChange>(
        ThreatChangeInfo{squares[slider_index],
                         squares[victim_index],
                         static_cast<Piece>(pieces[slider_index]),
                         static_cast<Piece>(pieces[victim_index])});
  }
#endif
}

template void ThreatAccumulatorChange::PushDiscoveredThreats<false>(
    geometry::Vector squares,
    geometry::Vector pieces,
    geometry::BitRays sliders,
    geometry::BitRays victims);
template void ThreatAccumulatorChange::PushDiscoveredThreats<true>(
    geometry::Vector squares,
    geometry::Vector pieces,
    geometry::BitRays sliders,
    geometry::BitRays victims);

template <bool kPutPiece, bool kChangesOccupancy>
void ThreatAccumulatorChange::UpdateThreatsForPiece(const BoardState& state,
                                                    Piece colored_piece,
                                                    Square square) {
  using BitRays = geometry::BitRays;

  const auto squares = geometry::Permuation(square);
  const auto pieces = geometry::PermuteMailbox(squares, state.mailbox);
  const auto bits = geometry::TranslateColoredPiecesToBits(pieces);

  const BitRays closest = geometry::ClosestOccupied(bits);
  const BitRays outgoing =
      geometry::OutgoingThreats(colored_piece, bits, closest);
  const BitRays incoming =
      geometry::IncomingThreats(colored_piece, bits, closest);

  PushFocusThreats<kPutPiece, ThreatDirection::Outgoing>(
      squares, pieces, outgoing, colored_piece, square);
  PushFocusThreats<kPutPiece, ThreatDirection::Incoming>(
      squares, pieces, incoming, colored_piece, square);

  if constexpr (kChangesOccupancy) {
    const BitRays sliders = geometry::IncomingSliders(bits, closest);

    const BitRays slider_victims = std::rotr(
        closest & geometry::NonKing(bits) & 0xFEFEFEFEFEFEFEFEULL, 32);
    const BitRays valid_slider_threat =
        geometry::BitRayFill(slider_victims) & geometry::BitRayFill(sliders);

    PushDiscoveredThreats<!kPutPiece>(squares,
                                      pieces,
                                      sliders & valid_slider_threat,
                                      slider_victims & valid_slider_threat);
  }
}

void ThreatAccumulatorChange::UpdateThreatsForMove(
    const BoardState& state, const PsqtAccumulatorChange& change) {
  BoardState board = state;
  const auto& moved = change.sub_0;
  const auto& landed = change.add_0;

  // Lift the moving piece off its square
  UpdateThreatsForPiece<false, true>(
      board, PieceFromTypeAndColor(moved.piece, moved.color), moved.square);
  board.RemovePiece<false>(moved.square, moved.color);

  // A capture on the destination only swaps its occupant, so the rays it
  // blocks stay blocked
  if (change.type == PsqtAccumulatorChange::kCapture &&
      change.sub_1.square == landed.square) {
    const auto& captured = change.sub_1;
    UpdateThreatsForPiece<false, false>(
        board,
        PieceFromTypeAndColor(captured.piece, captured.color),
        captured.square);
    board.RemovePiece<false>(captured.square, captured.color);
    board.PlacePiece<false>(landed.square, landed.piece, landed.color);
    UpdateThreatsForPiece<true, false>(
        board,
        PieceFromTypeAndColor(landed.piece, landed.color),
        landed.square);
    return;
  }

  // The en passant pawn or castling rook leaves before anything lands
  if (change.type != PsqtAccumulatorChange::kNormal) {
    const auto& removed = change.sub_1;
    UpdateThreatsForPiece<false, true>(
        board,
        PieceFromTypeAndColor(removed.piece, removed.color),
        removed.square);
    board.RemovePiece<false>(removed.square, removed.color);
  }

  // Put the moving piece down
  board.PlacePiece<false>(landed.square, landed.piece, landed.color);
  UpdateThreatsForPiece<true, true>(
      board, PieceFromTypeAndColor(landed.piece, landed.color), landed.square);

  // The castling rook lands last
  if (change.type == PsqtAccumulatorChange::kCastle) {
    const auto& rook = change.add_1;
    board.PlacePiece<false>(rook.square, rook.piece, rook.color);
    UpdateThreatsForPiece<true, true>(
        board, PieceFromTypeAndColor(rook.piece, rook.color), rook.square);
  }
}

template <bool kAddChange>
void ThreatAccumulatorChange::UpdatePawnPairsForSquares(
    const BoardState& state, BitBoard updated_squares) {
  BitBoard candidates = state.Pawns();
  const auto changed_pawns = updated_squares & candidates;
  if (!changed_pawns) {
    return;
  }

  std::array<U8, 2> square_flips;
  for (const Color perspective : {kWhite, kBlack}) {
    const Square king_square = state.King(perspective).GetLsb();
    square_flips[perspective] =
        (0b111000 * perspective) | (0b111 * (king_square.File() >= kFileE));
  }

  // Remove processed pawns from candidates for captures and en passant
  for (const Square pawn_square : changed_pawns) {
    candidates &= ~BitBoard::FromSquare(pawn_square);

    const auto pawn_color = state.GetPieceColor(pawn_square);
    std::array<pawn_pair::PawnId, 2> first_ids;
    for (const Color perspective : {kWhite, kBlack}) {
      first_ids[perspective] = pawn_pair::GetPawnId(
          pawn_square ^ square_flips[perspective], pawn_color, perspective);
    }

    for (const Square other :
         (candidates & pawn_pair::kAdjacentFileMasks[pawn_square])) {
      const auto other_color = state.GetPieceColor(other);

      PawnPairChangeInfo change;
      for (const Color perspective : {kWhite, kBlack}) {
        const auto second_id = pawn_pair::GetPawnId(
            other ^ square_flips[perspective], other_color, perspective);
        change.indices[perspective] =
            pawn_pair::GetPawnIndex(first_ids[perspective], second_id);
      }

      PushChangeInfo<kAddChange>(change);
    }
  }
}

template void ThreatAccumulatorChange::UpdatePawnPairsForSquares<false>(
    const BoardState& state, BitBoard updated_squares);
template void ThreatAccumulatorChange::UpdatePawnPairsForSquares<true>(
    const BoardState& state, BitBoard updated_squares);

ThreatFeaturePolicy::Weight const* ThreatFeaturePolicy::PawnPairRow(
    Color perspective,
    Square king_square,
    Square first,
    Color first_color,
    Square second,
    Color second_color) {
  const auto index = pawn_pair::GetPawnPairIndex(
      first, first_color, second, second_color, perspective, king_square);
  return network->threat_weights[index].as_array().data();
}

void ThreatPerspectiveAccumulator::ApplyChange(
    const ThreatPerspectiveAccumulator& previous,
    const ThreatAccumulatorChange& change,
    I16 const* const* psqt_adds,
    int num_psqt_adds,
    I16 const* const* psqt_subs,
    int num_psqt_subs,
    Color perspective,
    Square king_square) {
  constexpr int kMaxRows = ThreatAccumulatorChange::kMaxThreatRows +
                           ThreatAccumulatorChange::kMaxPawnPairRows;
  std::array<Weight const*, kMaxRows> add_rows;
  U16 num_add = 0;
  std::array<Weight const*, kMaxRows> sub_rows;
  U16 num_sub = 0;

  const U8 square_flip =
      ThreatFeaturePolicy::SquareFlip(perspective, king_square);
  const U8 pair_flip = ThreatFeaturePolicy::PairFlip(perspective);

  for (int i = 0; i < change.threat_adds.Size(); ++i) {
    const auto& add = change.threat_adds[i];
    const auto [row, valid] =
        ThreatFeaturePolicy::FeatureRow(add.pair() ^ pair_flip,
                                        add.attacker_square() ^ square_flip,
                                        add.victim_square() ^ square_flip);
    __builtin_prefetch(row);
    add_rows[num_add] = row;
    num_add += valid;
  }
  for (int i = 0; i < change.threat_subs.Size(); ++i) {
    const auto& sub = change.threat_subs[i];
    const auto [row, valid] =
        ThreatFeaturePolicy::FeatureRow(sub.pair() ^ pair_flip,
                                        sub.attacker_square() ^ square_flip,
                                        sub.victim_square() ^ square_flip);
    __builtin_prefetch(row);
    sub_rows[num_sub] = row;
    num_sub += valid;
  }

  for (int i = 0; i < change.pawn_pair_adds.Size(); ++i) {
    const auto add = change.pawn_pair_adds[i];
    const auto* row =
        network->threat_weights[add.indices[perspective]].as_array().data();
    __builtin_prefetch(row);
    add_rows[num_add++] = row;
  }
  for (int i = 0; i < change.pawn_pair_subs.Size(); ++i) {
    const auto sub = change.pawn_pair_subs[i];
    const auto* row =
        network->threat_weights[sub.indices[perspective]].as_array().data();
    __builtin_prefetch(row);
    sub_rows[num_sub++] = row;
  }

  ApplyDeltas(&previous[0],
              add_rows.data(),
              num_add,
              sub_rows.data(),
              num_sub,
              psqt_adds,
              num_psqt_adds,
              psqt_subs,
              num_psqt_subs);
}

}  // namespace nnue
