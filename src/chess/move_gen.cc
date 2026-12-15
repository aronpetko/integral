#include "move_gen.h"
#include <bit>

#include "../../shared/simd.h"

#if !BUILD_HAS_NEON
#include <immintrin.h>
#endif

#include "../magics/attacks.h"
#include "../magics/precomputed.h"
#include "bitboard.h"
#include "board.h"

namespace move_gen {

namespace {

// Vector containing the numbers 0..63
inline constexpr auto kIota = [] {
  std::array<U8, 64> iota{};
  for (U8 i = 0; i < 64; i++) iota[i] = i;
  return iota;
}();

inline void AddMoves(MoveList &move_list, Square from, BitBoard to_bb) {
#if BUILD_HAS_AVX512VBMI2
  if (!to_bb) return;

  constexpr size_t kMaxCount = 16;
  assert(to_bb.PopCount() <= kMaxCount);
  using V = simd::Vector<U16, kMaxCount>;

  const auto mask = to_bb.AsU64();

  // to_vec contains only the squares set in to_bb (up to 16 values).
  const auto to_vec =
      std::bit_cast<V>(_mm256_cvtepi8_epi16(_mm512_castsi512_si128(
          _mm512_maskz_compress_epi8(mask, _mm512_loadu_si512(kIota.data())))));
  const auto from_vec = simd::Set<U16, kMaxCount>(from);

  const auto v = (to_vec << 6) + from_vec;

  move_list.UnsafeWrite([&](Move *ptr) {
    _mm256_storeu_si256(reinterpret_cast<__m256i *>(ptr),
                        std::bit_cast<__m256i>(v));
    return std::popcount(mask);
  });
#else
  for (Square to : to_bb) {
    move_list.Push(Move(from, to));
  }
#endif
}

inline void AddQueenMoves(MoveList &move_list, Square from, BitBoard to_bb) {
#if BUILD_HAS_AVX512VBMI2
  if (!to_bb) return;

  constexpr size_t kMaxCount = 32;
  assert(to_bb.PopCount() <= kMaxCount);
  using V = simd::Vector<U16, kMaxCount>;

  const auto mask = to_bb.AsU64();

  // to_vec contains only the squares set in to_bb (up to 32 values).
  const auto to_vec =
      std::bit_cast<V>(_mm512_cvtepi8_epi16(_mm512_castsi512_si256(
          _mm512_maskz_compress_epi8(mask, _mm512_loadu_si512(kIota.data())))));
  const auto from_vec = simd::Set<U16, kMaxCount>(from);

  const auto v = (to_vec << 6) + from_vec;

  move_list.UnsafeWrite([&](Move *ptr) {
    _mm512_storeu_si512(reinterpret_cast<__m512i *>(ptr),
                        std::bit_cast<__m512i>(v));
    return std::popcount(mask);
  });
#else
  for (Square to : to_bb) {
    move_list.Push(Move(from, to));
  }
#endif
}

template <I32 offset>
inline void AddPawnMoves(MoveList &move_list, BitBoard to_bb) {
#if BUILD_HAS_AVX512VBMI2
  if (!to_bb) return;

  constexpr size_t kMaxCount = 8;
  assert(to_bb.PopCount() <= kMaxCount);
  using V = simd::Vector<U16, kMaxCount>;

  const auto mask = to_bb.AsU64();

  // to_vec contains only the squares set in to_bb (up to 8 values).
  const auto to_vec = std::bit_cast<V>(_mm_cvtepi8_epi16(_mm512_castsi512_si128(
      _mm512_maskz_compress_epi8(mask, _mm512_loadu_si512(kIota.data())))));
  const auto offset_vec = simd::Set<U16, kMaxCount>(static_cast<U16>(offset));

  const auto v = (to_vec << 6) + (to_vec + offset_vec);

  move_list.UnsafeWrite([&](Move *ptr) {
    _mm_storeu_si128(reinterpret_cast<__m128i *>(ptr),
                     std::bit_cast<__m128i>(v));
    return std::popcount(mask);
  });
#else
  for (Square to : to_bb) {
    const Square from = to + offset;
    move_list.Push(Move(from, to));
  }
#endif
}

template <I32 offset>
inline void AddEnPassant(MoveList &move_list, BitBoard to_bb) {
  for (Square to : to_bb) {
    const Square from = to + offset;
    move_list.Push(Move(from, to, MoveType::kEnPassant));
  }
}

template <I32 offset>
void AddPromotions(MoveList &move_list, BitBoard to_bb) {
  for (Square to : to_bb) {
    const Square from = to + offset;
    move_list.Push(Move(from, to, PromotionType::kQueen));
    move_list.Push(Move(from, to, PromotionType::kKnight));
    move_list.Push(Move(from, to, PromotionType::kRook));
    move_list.Push(Move(from, to, PromotionType::kBishop));
  }
}

}  // namespace

constexpr std::array<BitBoard, 64> GenerateKnightMasks() {
  std::array<BitBoard, 64> masks{};
  for (int square = 0; square < kSquareCount; square++) {
    const BitBoard src_mask = BitBoard::FromSquare(square);
    masks[square] |= (src_mask & ~kFileMasks[kFileH]) << 17;
    masks[square] |= (src_mask & ~(kFileMasks[kFileH] | kFileMasks[kFileG]))
                  << 10;
    masks[square] |=
        (src_mask & ~(kFileMasks[kFileH] | kFileMasks[kFileG])) >> 6;
    masks[square] |= (src_mask & ~kFileMasks[kFileH]) >> 15;
    masks[square] |= (src_mask & ~kFileMasks[kFileA]) << 15;
    masks[square] |= (src_mask & ~(kFileMasks[kFileA] | kFileMasks[kFileB]))
                  << 6;
    masks[square] |=
        (src_mask & ~(kFileMasks[kFileA] | kFileMasks[kFileB])) >> 10;
    masks[square] |= (src_mask & ~kFileMasks[kFileA]) >> 17;
  }
  return masks;
}

constexpr std::array<BitBoard, 64> GenerateKingMasks() {
  std::array<BitBoard, 64> masks{};
  for (int square = 0; square < kSquareCount; square++) {
    const BitBoard src_mask = BitBoard::FromSquare(square);

    masks[square] |= Shift<Direction::kNorth>(src_mask);
    masks[square] |= Shift<Direction::kSouth>(src_mask);
    masks[square] |= Shift<Direction::kEast>(src_mask);
    masks[square] |= Shift<Direction::kWest>(src_mask);
    masks[square] |= Shift<Direction::kNorthEast>(src_mask);
    masks[square] |= Shift<Direction::kNorthWest>(src_mask);
    masks[square] |= Shift<Direction::kSouthEast>(src_mask);
    masks[square] |= Shift<Direction::kSouthWest>(src_mask);
  }
  return masks;
}

constexpr std::array<std::array<BitBoard, 64>, 2> GeneratePawnAttackMasks() {
  std::array<std::array<BitBoard, 64>, 2> masks{};
  for (int square = 0; square < kSquareCount; square++) {
    const BitBoard src_mask = BitBoard::FromSquare(square);

    masks[Color::kWhite][square] |= Shift<Direction::kNorthEast>(src_mask);
    masks[Color::kWhite][square] |= Shift<Direction::kNorthWest>(src_mask);
    masks[Color::kBlack][square] |= Shift<Direction::kSouthEast>(src_mask);
    masks[Color::kBlack][square] |= Shift<Direction::kSouthWest>(src_mask);
  }
  return masks;
}

constexpr std::array<std::array<BitBoard, 64>, 64> GenerateRayBetweenMasks() {
  std::array<std::array<BitBoard, 64>, 64> masks{};
  for (int square = 0; square < kSquareCount; square++) {
    const BitBoard src_mask = BitBoard::FromSquare(square);
    const BitBoard src_bishop_rays =
        magics::attacks::GenerateBishopMoves(Square(square), 0ULL);
    const BitBoard src_rook_rays =
        magics::attacks::GenerateRookMoves(Square(square), 0ULL);

    for (int other_square = 0; other_square < kSquareCount; other_square++) {
      if (square == other_square) {
        continue;
      }

      const BitBoard dest_mask = BitBoard::FromSquare(other_square);
      if (src_bishop_rays & dest_mask) {
        // Calculate the rays between square and other_square
        masks[square][other_square] =
            magics::attacks::GenerateBishopMoves(Square(square), dest_mask) &
            magics::attacks::GenerateBishopMoves(Square(other_square),
                                                 src_mask);
      } else if (src_rook_rays & dest_mask) {
        // Calculate the rays between square and other_square
        masks[square][other_square] =
            magics::attacks::GenerateRookMoves(Square(square), dest_mask) &
            magics::attacks::GenerateRookMoves(Square(other_square), src_mask);
      }
    }
  }
  return masks;
}

constexpr std::array<std::array<BitBoard, 64>, 64>
GenerateRayIntersectingMasks() {
  std::array<std::array<BitBoard, 64>, 64> masks{};
  for (int square = 0; square < kSquareCount; square++) {
    const BitBoard src_mask = BitBoard::FromSquare(square);
    const BitBoard src_bishop_rays =
        magics::attacks::GenerateBishopMoves(Square(square), 0ULL);
    const BitBoard src_rook_rays =
        magics::attacks::GenerateRookMoves(Square(square), 0ULL);

    for (int other_square = 0; other_square < kSquareCount; other_square++) {
      if (square == other_square) {
        continue;
      }

      const BitBoard dest_mask = BitBoard::FromSquare(other_square);
      if (src_bishop_rays & dest_mask) {
        // Calculate the rays that intersect square and other_square
        masks[square][other_square] =
            (src_mask | src_bishop_rays) &
            (dest_mask |
             magics::attacks::GenerateBishopMoves(Square(other_square), 0ULL));
      } else if (src_rook_rays & dest_mask) {
        // Calculate the rays that intersect square and other_square
        masks[square][other_square] =
            (src_mask | src_rook_rays) &
            (dest_mask |
             magics::attacks::GenerateRookMoves(Square(other_square), 0ULL));
      }
    }
  }
  return masks;
}

constexpr auto kKnightMasks = GenerateKnightMasks();
constexpr auto kKingMasks = GenerateKingMasks();
constexpr auto kPawnAttackMasks = GeneratePawnAttackMasks();
// Must be const because magic attacks are initialized at runtime
const auto kRayBetweenMasks = GenerateRayBetweenMasks();
const auto kRayIntersectingMasks = GenerateRayIntersectingMasks();

BitBoard PawnPushMoves(Square square, const BoardState &state) {
  BitBoard moves, bb_pos = BitBoard::FromSquare(square),
                  occupied = state.Occupied();

  const auto color = state.GetPieceColor(square);
  if (color == Color::kWhite) {
    BitBoard up = Shift<Direction::kNorth>(bb_pos) & ~occupied;
    moves |= up;

    if (up && (bb_pos & kRankMasks[kRank2])) {
      BitBoard up_up = Shift<Direction::kNorth>(up) & ~occupied;
      moves |= up_up;
    }
  } else {
    BitBoard down = Shift<Direction::kSouth>(bb_pos) & ~occupied;
    moves |= down;

    if (down && (bb_pos & kRankMasks[kRank7])) {
      BitBoard down_down = Shift<Direction::kSouth>(down) & ~occupied;
      moves |= down_down;
    }
  }

  return moves;
}

BitBoard PawnAttacks(BitBoard pawns, Color side) {
  if (side == Color::kWhite) {
    return Shift<Direction::kNorthEast>(pawns) |
           Shift<Direction::kNorthWest>(pawns);
  } else {
    return Shift<Direction::kSouthEast>(pawns) |
           Shift<Direction::kSouthWest>(pawns);
  }
}

BitBoard PawnAttacks(Square square, Color side) {
  return kPawnAttackMasks[side][square];
}

BitBoard KnightMoves(Square square) {
  return kKnightMasks[square];
}

BitBoard BishopMoves(Square square, const BitBoard &occupied) {
  const auto &index = magics::attacks::GetBishopAttackIndex(square, occupied);
  return magics::attacks::kBishopAttacks[square][index];
}

BitBoard RookMoves(Square square, const BitBoard &occupied) {
  const auto &index = magics::attacks::GetRookAttackIndex(square, occupied);
  return magics::attacks::kRookAttacks[square][index];
}

BitBoard QueenMoves(Square square, const BitBoard &occupied) {
  return BishopMoves(square, occupied) | RookMoves(square, occupied);
}

BitBoard KingAttacks(Square square) {
  return kKingMasks[square];
}

BitBoard CastlingMoves(Color side, const BoardState &state) {
  BitBoard moves;

  const Square king_square = state.King(side).GetLsb();
  const BitBoard occupied = state.Occupied();

  for (const auto castle_side :
       {CastleRights::kKingside, CastleRights::kQueenside}) {
    if (!state.castle_rights.CanCastle(side, castle_side)) {
      continue;
    }

    const Square rook_square =
        state.castle_rights.CastleRookSquare(side, castle_side);
    const auto index = CastleRights::CastleIndex(side, castle_side);

    const BitBoard travelled =
        CastlePath(king_square, kKingCastleTargets[index]) |
        CastlePath(rook_square, kRookCastleTargets[index]);
    const BitBoard blockers = occupied & ~(BitBoard::FromSquare(king_square) |
                                           BitBoard::FromSquare(rook_square));

    if (!(travelled & blockers)) {
      moves.SetBit(rook_square);
    }
  }

  return moves;
}

BitBoard GetAttackersTo(const BoardState &state,
                        Square square,
                        const BitBoard &occupied,
                        Color attacker) {
  const BitBoard queens = state.Queens();

  BitBoard attackers;
  attackers |= PawnAttacks(square, FlipColor(attacker)) & state.Pawns();
  attackers |= KnightMoves(square) & state.Knights();
  attackers |= BishopMoves(square, occupied) & (state.Bishops() | queens);
  attackers |= RookMoves(square, occupied) & (state.Rooks() | queens);
  attackers |= KingAttacks(square) & state.Kings();

  return attackers & state.Occupied(attacker);
}

BitBoard GetAttackersTo(const BoardState &state,
                        Square square,
                        Color attacker) {
  const BitBoard occupied = state.Occupied();
  const BitBoard queens = state.Queens();

  BitBoard attackers;
  attackers |= PawnAttacks(square, FlipColor(attacker)) & state.Pawns();
  attackers |= KnightMoves(square) & state.Knights();
  attackers |= BishopMoves(square, occupied) & (state.Bishops() | queens);
  attackers |= RookMoves(square, occupied) & (state.Rooks() | queens);
  attackers |= KingAttacks(square) & state.Kings();

  return attackers & state.Occupied(attacker);
}

BitBoard GetSlidingAttackersTo(const BoardState &state,
                               Square square,
                               const BitBoard &occupied,
                               Color attacker) {
  const BitBoard queens = state.Queens();

  BitBoard attackers;
  attackers |= BishopMoves(square, occupied) & (state.Bishops() | queens);
  attackers |= RookMoves(square, occupied) & (state.Rooks() | queens);

  return attackers & state.Occupied(attacker);
}

BitBoard GetPieceAttacks(Square square,
                         PieceType piece_type,
                         Color side,
                         BitBoard occupied) {
  switch (piece_type) {
    case PieceType::kPawn:
      return PawnAttacks(square, side);
    case PieceType::kKnight:
      return KnightMoves(square);
    case PieceType::kBishop:
      return BishopMoves(square, occupied);
    case PieceType::kRook:
      return RookMoves(square, occupied);
    case PieceType::kQueen:
      return QueenMoves(square, occupied);
    case PieceType::kKing:
      return KingAttacks(square);
    default:
      return 0;
  }
}

BitBoard CastlePath(Square from, Square to) {
  return kRayBetweenMasks[from][to] | BitBoard::FromSquare(to);
}

BitBoard RayBetween(Square first, Square second) {
  return kRayBetweenMasks[first][second];
}

BitBoard RayIntersecting(Square first, Square second) {
  return kRayIntersectingMasks[first][second];
}

template <MoveGenType move_type>
void AddPawnMoves(const Board &board, MoveList &move_list) {
  auto &state = board.GetState();

  const BitBoard occupied = state.Occupied();
  const BitBoard their_pieces = state.Occupied(FlipColor(state.turn));

  BitBoard targets = 0;
  if constexpr (move_type & MoveGenType::kQuiet) targets = ~occupied;
  if constexpr (move_type & MoveGenType::kNoisy)
    targets |= kRankMasks[kRank8] | kRankMasks[kRank1];

  const BitBoard en_passant = state.en_passant != Squares::kNoSquare
                                ? BitBoard::FromSquare(state.en_passant)
                                : 0;

  const BitBoard pawns = state.Pawns(state.turn);

  if (state.turn == Color::kWhite) {
    const BitBoard promoting_pawns = pawns & kRankMasks[kRank7];
    const BitBoard non_promoting_pawns = ~promoting_pawns & pawns;

    if (move_type & MoveGenType::kQuiet) {
      // Single pushes
      const BitBoard pushed_pawns =
          Shift<Direction::kNorth>(non_promoting_pawns) & ~occupied;
      AddPawnMoves<-8>(move_list, pushed_pawns);
      // Double pushes
      AddPawnMoves<-16>(
          move_list,
          Shift<Direction::kNorth>(pushed_pawns & kRankMasks[kRank3]) &
              ~occupied);
    }

    if (move_type & MoveGenType::kNoisy) {
      // Push promotions
      AddPromotions<-8>(move_list,
                        Shift<Direction::kNorth>(promoting_pawns) & ~occupied);
      // Left capture promotions
      AddPromotions<-7>(
          move_list,
          Shift<Direction::kNorthWest>(promoting_pawns) & their_pieces);
      // Right capture promotions
      AddPromotions<-9>(
          move_list,
          Shift<Direction::kNorthEast>(promoting_pawns) & their_pieces);
      // Left captures
      AddPawnMoves<-7>(
          move_list,
          Shift<Direction::kNorthWest>(non_promoting_pawns) & their_pieces);
      // Right captures
      AddPawnMoves<-9>(
          move_list,
          Shift<Direction::kNorthEast>(non_promoting_pawns) & their_pieces);
      // En passant captures
      if (en_passant) {
        // Left en passant
        AddEnPassant<-7>(move_list,
                         Shift<Direction::kNorthWest>(pawns) & en_passant);
        // Right en passant
        AddEnPassant<-9>(move_list,
                         Shift<Direction::kNorthEast>(pawns) & en_passant);
      }
    }
  } else {
    const BitBoard promoting_pawns = pawns & kRankMasks[kRank2];
    const BitBoard non_promoting_pawns = ~promoting_pawns & pawns;

    if (move_type & MoveGenType::kQuiet) {
      // Single pushes
      const BitBoard pushed_pawns =
          Shift<Direction::kSouth>(non_promoting_pawns) & ~occupied;
      AddPawnMoves<+8>(move_list, pushed_pawns);
      // Double pushes
      AddPawnMoves<+16>(
          move_list,
          Shift<Direction::kSouth>(pushed_pawns & kRankMasks[kRank6]) &
              ~occupied);
    }

    if (move_type & MoveGenType::kNoisy) {
      // Push promotions
      AddPromotions<+8>(move_list,
                        Shift<Direction::kSouth>(promoting_pawns) & ~occupied);
      // Left capture promotions
      AddPromotions<+7>(
          move_list,
          Shift<Direction::kSouthEast>(promoting_pawns) & their_pieces);
      // Right capture promotions
      AddPromotions<+9>(
          move_list,
          Shift<Direction::kSouthWest>(promoting_pawns) & their_pieces);
      // Left captures
      AddPawnMoves<+7>(
          move_list,
          Shift<Direction::kSouthEast>(non_promoting_pawns) & their_pieces);
      // Right captures
      AddPawnMoves<+9>(
          move_list,
          Shift<Direction::kSouthWest>(non_promoting_pawns) & their_pieces);
      // En passant captures
      if (en_passant) {
        // Left en passant
        AddEnPassant<+9>(move_list,
                         Shift<Direction::kSouthWest>(pawns) & en_passant);
        // Right en passant
        AddEnPassant<+7>(move_list,
                         Shift<Direction::kSouthEast>(pawns) & en_passant);
      }
    }
  }
}

template MoveList GenerateMoves<MoveGenType::kAll>(const Board &board);
template MoveList GenerateMoves<MoveGenType::kQuiet>(const Board &board);
template MoveList GenerateMoves<MoveGenType::kNoisy>(const Board &board);

template <MoveGenType move_type>
MoveList GenerateMoves(const Board &board) {
  MoveList move_list;
  const auto &state = board.GetState();

  const BitBoard occupied = state.Occupied();
  const BitBoard &their_pieces = state.Occupied(FlipColor(state.turn));

  BitBoard targets = 0;
  if constexpr (move_type & MoveGenType::kQuiet) targets |= ~occupied;
  if constexpr (move_type & MoveGenType::kNoisy) targets |= their_pieces;

  const Square king_square = state.King(state.turn).GetLsb();
  if (state.checkers.MoreThanOne()) {
    // Only king moves are legal if there's multiple pieces checking the king
    AddMoves(move_list, king_square, KingAttacks(king_square) & targets);
    return move_list;
  }

  AddPawnMoves<move_type>(board, move_list);

  // Other piece moves
  for (Square from : state.Knights(state.turn) & ~state.pinned[state.turn]) {
    AddMoves(move_list, from, KnightMoves(from) & targets);
  }

  for (Square from : state.Bishops(state.turn)) {
    AddMoves(move_list, from, BishopMoves(from, occupied) & targets);
  }

  for (Square from : state.Rooks(state.turn)) {
    AddMoves(move_list, from, RookMoves(from, occupied) & targets);
  }

  for (Square from : state.Queens(state.turn)) {
    AddQueenMoves(move_list, from, QueenMoves(from, occupied) & targets);
  }

  AddMoves(move_list, king_square, KingAttacks(king_square) & targets);

  if constexpr (move_type & MoveGenType::kQuiet) {
    if (!state.checkers) {
      for (Square to : CastlingMoves(state.turn, state)) {
        move_list.Push(Move(king_square, to, MoveType::kCastle));
      }
    }
  }

  return move_list;
}

}  // namespace move_gen
