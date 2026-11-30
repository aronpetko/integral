#include "threat_accumulator.h"

#include <bit>
#include <map>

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

template <bool kAddChange, char which>
void ThreatAccumulatorChange::PushChangeInfoDebug(ThreatChangeInfo info) {
  switch (which) {
    case 'a':
      if constexpr (kAddChange) {
        threat_adds_debug_a.Push(info);
      } else {
        threat_subs_debug_a.Push(info);
      }
      break;
    case 'b':
      if constexpr (kAddChange) {
        threat_adds_debug_b.Push(info);
      } else {
        threat_subs_debug_b.Push(info);
      }
      break;
    default:
      assert(false);
      break;
  }
}

template <bool kAddChange>
void ThreatAccumulatorChange::PushChangeInfo(ThreatChangeInfo info) {
  if constexpr (kAddChange) {
    threat_adds.Push(info);
  } else {
    threat_subs.Push(info);
  }
  if constexpr (kAddChange) {
    threat_adds_debug_a.Push(info);
  } else {
    threat_subs_debug_a.Push(info);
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
  for (; br != 0; br &= br - 1) {
    int index = std::countr_zero(br);

    switch (kThreatDirection) {
      case ThreatDirection::Incoming:
        if (HasThreatFeatures(
                TypeFromColoredPiece(static_cast<Piece>(pieces[index])),
                TypeFromColoredPiece(focus_piece)))
          PushChangeInfo<kPutPiece>(
              {.attacker_square = squares[index],
               .victim_square = focus_square,
               .pair = threats::PackThreatPair(
                   static_cast<Piece>(pieces[index]), focus_piece)});
        break;
      case ThreatDirection::Outgoing:
        if (HasThreatFeatures(
                TypeFromColoredPiece(focus_piece),
                TypeFromColoredPiece(static_cast<Piece>(pieces[index]))))
          PushChangeInfo<kPutPiece>(
              {.attacker_square = focus_square,
               .victim_square = squares[index],
               .pair = threats::PackThreatPair(
                   focus_piece, static_cast<Piece>(pieces[index]))});
        break;
    }
  }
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
  for (; sliders && victims; sliders &= sliders - 1, victims &= victims - 1) {
    int slider_index = std::countr_zero(sliders);
    int victim_index = (std::countr_zero(victims) + 32) % 64;

    if (HasThreatFeatures(
            TypeFromColoredPiece(static_cast<Piece>(pieces[slider_index])),
            TypeFromColoredPiece(static_cast<Piece>(pieces[victim_index]))))
      PushChangeInfo<kAddChange>(
          {.attacker_square = squares[slider_index],
           .victim_square = squares[victim_index],
           .pair = threats::PackThreatPair(
               static_cast<Piece>(pieces[slider_index]),
               static_cast<Piece>(pieces[victim_index]))});
  }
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
  {
    threat_adds_debug_a.Clear();
    threat_subs_debug_a.Clear();
    threat_adds_debug_b.Clear();
    threat_subs_debug_b.Clear();
  }

  using BitRays = geometry::BitRays;

  auto squares = geometry::kPermutation[square];
  auto pieces = geometry::PermuteMailbox(squares, state.mailbox);
  auto bits = geometry::TranslateColoredPiecesToBits(pieces);

  BitRays closest = geometry::ClosestOccupied(bits);
  BitRays outgoing = geometry::OutgoingThreats(colored_piece, closest);
  BitRays incoming = geometry::IncomingThreats(bits, closest);

  if (TypeFromColoredPiece(colored_piece) != PieceType::kKing) {
    PushFocusThreats<kPutPiece, ThreatDirection::Outgoing>(
        squares, pieces, outgoing, colored_piece, square);
    PushFocusThreats<kPutPiece, ThreatDirection::Incoming>(
        squares, pieces, incoming, colored_piece, square);
  }

  if constexpr (kChangesOccupancy) {
    BitRays sliders = geometry::IncomingSliders(bits, closest);

    BitRays slider_victims = std::rotr(
        closest & geometry::NonKing(bits) & 0xFEFEFEFEFEFEFEFEULL, 32);
    BitRays valid_slider_threat =
        geometry::BitRayFill(slider_victims) & geometry::BitRayFill(sliders);

    PushDiscoveredThreats<!kPutPiece>(squares,
                                      pieces,
                                      sliders & valid_slider_threat,
                                      slider_victims & valid_slider_threat);
  }

  {
    const auto piece_type = TypeFromColoredPiece(colored_piece);
    const auto piece_color = ColorFromColoredPiece(colored_piece);
    const auto occupied = state.Occupied();
    const auto rook_attacks = move_gen::RookMoves(square, occupied);
    const auto bishop_attacks = move_gen::BishopMoves(square, occupied);
    const auto queens = state.Queens();
    const auto rook_sliders = (queens | state.Rooks()) & rook_attacks;
    const auto bishop_sliders = (queens | state.Bishops()) & bishop_attacks;

    const auto victims = state.KinglessOccupied();
    const auto push_blocked = [&](BitBoard sliders, BitBoard attacks) {
      for (const Square slider_sq : sliders) {
        const auto behind = attacks & victims &
                            move_gen::RayIntersecting(slider_sq, square) &
                            ~BitBoard::FromSquare(slider_sq);
        if (!behind) {
          continue;
        }

        const Square victim_sq = behind.GetLsb();
        const auto slider_type = state.GetPieceType(slider_sq);
        const auto victim_type = state.GetPieceType(victim_sq);
        if (!HasThreatFeatures(slider_type, victim_type)) {
          continue;
        }

        PushChangeInfoDebug<!kPutPiece, 'b'>(
            {.attacker_square = slider_sq,
             .victim_square = victim_sq,
             .pair = threats::PackThreatPair(
                 PieceFromTypeAndColor(slider_type,
                                       state.GetPieceColor(slider_sq)),
                 PieceFromTypeAndColor(victim_type,
                                       state.GetPieceColor(victim_sq)))});
      }
    };
    if constexpr (kChangesOccupancy) {
      push_blocked(rook_sliders, rook_attacks);
      push_blocked(bishop_sliders, bishop_attacks);
    }

    // Kings are neither valid attackers nor valid victims, so they only ever
    // affect the threat features by blocking rays
    if (piece_type != PieceType::kKing) {
      BitBoard attacks;
      switch (piece_type) {
        case PieceType::kBishop:
          attacks = bishop_attacks;
          break;
        case PieceType::kRook:
          attacks = rook_attacks;
          break;
        case PieceType::kQueen:
          attacks = rook_attacks | bishop_attacks;
          break;
        default:
          attacks = move_gen::GetPieceAttacks(
              square, piece_type, piece_color, occupied);
          break;
      }

      // Push all outgoing threats
      for (const Square attacked_sq :
           attacks& ValidVictims(state, piece_type)) {
        PushChangeInfoDebug<kPutPiece, 'b'>(
            {.attacker_square = square,
             .victim_square = attacked_sq,
             .pair = threats::PackThreatPair(
                 PieceFromTypeAndColor(piece_type, piece_color),
                 PieceFromTypeAndColor(state.GetPieceType(attacked_sq),
                                       state.GetPieceColor(attacked_sq)))});
      }

      // Push all incoming threats
      BitBoard incoming_threats =
          state.Knights() & move_gen::KnightMoves(square);
      if (HasThreatFeatures(PieceType::kPawn, piece_type)) {
        incoming_threats |= state.Pawns(Color::kBlack) &
                            move_gen::PawnAttacks(square, Color::kWhite);
        incoming_threats |= state.Pawns(Color::kWhite) &
                            move_gen::PawnAttacks(square, Color::kBlack);
      }
      if (HasThreatFeatures(PieceType::kRook, piece_type)) {
        incoming_threats |= rook_sliders;
      } else {
        incoming_threats |= rook_sliders & queens;
      }
      if (HasThreatFeatures(PieceType::kBishop, piece_type)) {
        incoming_threats |= bishop_sliders;
      } else {
        incoming_threats |= bishop_sliders & queens;
      }

      for (const Square attacker_sq : incoming_threats) {
        PushChangeInfoDebug<kPutPiece, 'b'>(
            {.attacker_square = attacker_sq,
             .victim_square = square,
             .pair = threats::PackThreatPair(
                 PieceFromTypeAndColor(state.GetPieceType(attacker_sq),
                                       state.GetPieceColor(attacker_sq)),
                 PieceFromTypeAndColor(piece_type, piece_color))});
      }
    }
  }

  {
    struct Counter {
      int a = 0;
      int b = 0;
    };
    std::map<ThreatChangeInfo, Counter> adds;
    std::map<ThreatChangeInfo, Counter> subs;

    while (!threat_adds_debug_a.Empty()) {
      const auto item = threat_adds_debug_a.PopBack();
      adds[item].a++;
    }
    while (!threat_adds_debug_b.Empty()) {
      const auto item = threat_adds_debug_b.PopBack();
      adds[item].b++;
    }
    while (!threat_subs_debug_a.Empty()) {
      const auto item = threat_subs_debug_a.PopBack();
      subs[item].a++;
    }
    while (!threat_subs_debug_b.Empty()) {
      const auto item = threat_subs_debug_b.PopBack();
      subs[item].b++;
    }

    bool terminate = false;
    for (auto const& [k, v] : adds) {
      if (v.a != 1 || v.b != 1) {
        fmt::println("adds: {} {} {:02x} : {} {}",
                     k.attacker_square.ToString(),
                     k.victim_square.ToString(),
                     k.pair,
                     v.a,
                     v.b);
        terminate = true;
      }
    }
    for (auto const& [k, v] : subs) {
      if (v.a != 1 || v.b != 1) {
        fmt::println("subs: {} {} {:02x} : {} {}",
                     k.attacker_square.ToString(),
                     k.victim_square.ToString(),
                     k.pair,
                     v.a,
                     v.b);
        terminate = true;
      }
    }
    if (terminate) {
      fmt::println(
          "square: {}, piece: {}", square.ToString(), (U8)colored_piece);
      state.Dump();
      fmt::println("closest: {:016x}", closest);
      fmt::println("incoming: {:016x}", incoming);
      fmt::println("outgoing: {:016x}", outgoing);
      std::terminate();
    }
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
        ThreatFeaturePolicy::FeatureRow(add.pair ^ pair_flip,
                                        add.attacker_square ^ square_flip,
                                        add.victim_square ^ square_flip);
    __builtin_prefetch(row);
    add_rows[num_add] = row;
    num_add += valid;
  }
  for (int i = 0; i < change.threat_subs.Size(); ++i) {
    const auto& sub = change.threat_subs[i];
    const auto [row, valid] =
        ThreatFeaturePolicy::FeatureRow(sub.pair ^ pair_flip,
                                        sub.attacker_square ^ square_flip,
                                        sub.victim_square ^ square_flip);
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
