#include "StudentAI.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <stdexcept>

namespace {

const std::array<std::pair<int, int>, 4> kDirections = {{
    {-1, -1}, {-1, 1}, {1, -1}, {1, 1},
}};
const std::array<int, 4> kWhiteOrder = {{0, 1, 2, 3}};
const std::array<int, 4> kBlackOrder = {{2, 3, 0, 1}};

const std::array<int, 4>& directionOrder(char side) {
    if (side == 'W') {
        return kWhiteOrder;
    }
    if (side == 'B') {
        return kBlackOrder;
    }
    throw std::invalid_argument("side must be W or B");
}

int directionCount(char side, bool king) {
    directionOrder(side);
    return king ? 4 : 2;
}

std::uint64_t mixZobrist(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

unsigned int countBits(BoardOptimized::Mask mask) {
    unsigned int count = 0;
    while (mask) {
        mask &= mask - 1;
        ++count;
    }
    return count;
}

BoardOptimized::Mask piecesForSide(
    const BoardOptimized& board, char side) {
    return side == 'B' ? board.black() : board.white();
}

double perspectiveScore(char side, int color, double score) {
    const char ownSide = color == 1 ? 'B' : 'W';
    return side == ownSide ? score : -score;
}

double materialScore(const BoardOptimized& board, int color) {
    const BoardOptimized::Mask kings = board.kings_;
    const BoardOptimized::Mask own = piecesForSide(board, color == 1 ? 'B' : 'W');
    const BoardOptimized::Mask opposing =
        piecesForSide(board, color == 1 ? 'W' : 'B');
    const double ownValue =
        countBits(own & ~kings) + 2.0 * countBits(own & kings);
    const double opposingValue =
        countBits(opposing & ~kings) + 2.0 * countBits(opposing & kings);
    return ownValue - opposingValue;
}

bool hasLegalMoves(const BoardOptimized& board, char side) {
    return board.allPossibleMoves(board.kings_, 0, side) != 0;
}

bool terminalScore(
    const BoardOptimized& board, int tieCount, int tieMax, int color,
    double& score) {
    if (tieCount >= tieMax) {
        score = 0.0;
        return true;
    }
    const bool blackCanMove = hasLegalMoves(board, 'B');
    const bool whiteCanMove = hasLegalMoves(board, 'W');
    if (blackCanMove && whiteCanMove) {
        return false;
    }
    if (!blackCanMove && !whiteCanMove) {
        score = 0.0;
        return true;
    }
    const char winner = blackCanMove ? 'B' : 'W';
    score = perspectiveScore(winner, color, 1000.0);
    return true;
}

double winScore(const BoardOptimized& board, int tieCount, int tieMax, int color) {
    double score = 0.0;
    terminalScore(board, tieCount, tieMax, color, score);
    return score;
}

double advancementScore(const BoardOptimized& board, int color) {
    const int lastRow = board.rows() - 1;
    if (lastRow == 0) {
        return 0.0;
    }

    double score = 0.0;
    for (const BoardOptimized::Square& square : board.coord()) {
        const BoardOptimized::Mask squareBit = board.bit(square.row, square.col);
        const bool isKing = (board.kings_ & squareBit) != 0;
        if (isKing) {
            continue;
        }
        if (board.black() & squareBit) {
            score += perspectiveScore(
                'B', color, static_cast<double>(square.row) / lastRow);
        } else if (board.white() & squareBit) {
            score += perspectiveScore(
                'W', color, static_cast<double>(lastRow - square.row) / lastRow);
        }
    }
    return score;
}

std::array<BoardOptimized::Mask, 3> centerMasks(
    const BoardOptimized& board) {
    std::array<BoardOptimized::Mask, 3> masks = {{0, 0, 0}};
    const int baseRows = board.rows() % 2 == 0 ? 2 : 1;
    const int baseCols = board.cols() % 2 == 0 ? 2 : 1;

    for (int tier = 0; tier < 3; ++tier) {
        const int height = std::min(board.rows(), baseRows + tier * 2);
        const int width = std::min(board.cols(), baseCols + tier * 2);
        const int firstRow = (board.rows() - height) / 2;
        const int firstCol = (board.cols() - width) / 2;
        for (const BoardOptimized::Square& square : board.coord()) {
            if (square.row >= firstRow && square.row < firstRow + height &&
                square.col >= firstCol && square.col < firstCol + width) {
                masks[tier] |= board.bit(square.row, square.col);
            }
        }
        if (tier > 0) {
            BoardOptimized::Mask inner = 0;
            for (int previous = 0; previous < tier; ++previous) {
                inner |= masks[previous];
            }
            masks[tier] &= ~inner;
        }
    }
    return masks;
}

double weightedOccupancy(
    BoardOptimized::Mask pieces, BoardOptimized::Mask kings) {
    return countBits(pieces & ~kings) + 1.5 * countBits(pieces & kings);
}

double centerControlScore(const BoardOptimized& board, int color) {
    const std::array<BoardOptimized::Mask, 3> masks = centerMasks(board);
    const double tierWeights[] = {3.0, 2.0, 1.0};
    double score = 0.0;
    for (int tier = 0; tier < 3; ++tier) {
        const BoardOptimized::Mask zone = masks[tier];
        const double own =
            weightedOccupancy(piecesForSide(board, color == 1 ? 'B' : 'W') & zone,
                              board.kings_);
        const double opposing =
            weightedOccupancy(piecesForSide(board, color == 1 ? 'W' : 'B') & zone,
                              board.kings_);
        score += tierWeights[tier] * (own - opposing);
    }
    return score;
}

double mobilityScore(const BoardOptimized& board, int color) {
    const BoardOptimized::Mask ownMoves = board.allPossibleMoves(
        board.kings_, 0, color == 1 ? 'B' : 'W');
    const BoardOptimized::Mask opposingMoves = board.allPossibleMoves(
        board.kings_, 0, color == 1 ? 'W' : 'B');
    return static_cast<double>(countBits(ownMoves)) - countBits(opposingMoves);
}

double kingPotentialScore(const BoardOptimized& board, int color) {
    const std::array<BoardOptimized::Mask, 3> masks = centerMasks(board);
    const double tierWeights[] = {3.0, 2.0, 1.0};
    double score = 0.0;
    for (int tier = 0; tier < 3; ++tier) {
        const BoardOptimized::Mask zone = masks[tier] & board.kings_;
        score += tierWeights[tier] *
                 (static_cast<double>(
                      countBits(piecesForSide(board, color == 1 ? 'B' : 'W') & zone)) -
                  countBits(piecesForSide(board, color == 1 ? 'W' : 'B') & zone));
    }
    return score;
}

double compositeScore(
    const BoardOptimized& position, int tieCount, int tieMax, int color) {
    double terminal = 0.0;
    if (terminalScore(position, tieCount, tieMax, color, terminal)) {
        return terminal;
    }
    return materialScore(position, color) +
           0.25 * advancementScore(position, color) +
           0.2 * centerControlScore(position, color) +
           0.1 * mobilityScore(position, color) +
           0.1 * kingPotentialScore(position, color);
}

} // namespace

std::uint64_t PositionCache::hashPosition(
    const BoardOptimized& board, int tieCount, int tieMax,
    int perspective) const {
    std::uint64_t hash = mixZobrist(
        0x243f6a8885a308d3ULL ^
        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(board.rows())) << 32) ^
        static_cast<std::uint32_t>(board.cols()) ^
        (static_cast<std::uint64_t>(board.parity()) << 48));
    hash ^= mixZobrist(
        0x13198a2e03707344ULL ^
        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(tieCount)) << 32) ^
        static_cast<std::uint32_t>(tieMax));
    hash ^= mixZobrist(0xa4093822299f31d0ULL ^ static_cast<std::uint32_t>(perspective));

    for (std::size_t square = 0; square < board.coord().size(); ++square) {
        const BoardOptimized::Mask squareBit =
            BoardOptimized::Mask(1) << square;
        if (board.white() & squareBit) {
            hash ^= mixZobrist(
                0x082efa98ec4e6c89ULL + square * 4 +
                ((board.kings_ & squareBit) ? 3 : 2));
        }
        if (board.black() & squareBit) {
            hash ^= mixZobrist(
                0x082efa98ec4e6c89ULL + square * 4 +
                ((board.kings_ & squareBit) ? 1 : 0));
        }
    }
    return hash;
}

bool PositionCache::lookup(
    const BoardOptimized& board, int tieCount, int tieMax,
    int perspective, double& score) const {
    const auto entry =
        evaluations_.find(hashPosition(board, tieCount, tieMax, perspective));
    if (entry == evaluations_.end()) {
        return false;
    }
    score = entry->second;
    return true;
}

void PositionCache::store(
    const BoardOptimized& board, int tieCount, int tieMax,
    int perspective, double score) {
    evaluations_[hashPosition(board, tieCount, tieMax, perspective)] = score;
}

BoardOptimized::BoardOptimized(int rows, int cols, int piecesPerSide, int parity)
    : crown_ends_chain(true), kings_(0), rows_(rows), cols_(cols), squares_(0),
      parity_(0), flipV_(false), mirror_(false), white_(0), black_(0), full_(0),
      neighbor_(), crown_() {
    if (rows <= 0 || cols <= 0) {
        throw std::invalid_argument("board dimensions must be positive");
    }

    squares_ = (rows_ * cols_ + 1) / 2;
    if (squares_ > 64) {
        throw std::invalid_argument("board has more than 64 playable squares");
    }
    full_ = squares_ == 64 ? ~Mask(0) : (Mask(1) << squares_) - 1;
    pickTransform(parity);
    initializeCoordinates();
    initializeBoard(piecesPerSide);
}

int BoardOptimized::rows() const { return rows_; }
int BoardOptimized::cols() const { return cols_; }
int BoardOptimized::parity() const { return parity_; }
BoardOptimized::Mask BoardOptimized::white() const { return white_; }
BoardOptimized::Mask BoardOptimized::black() const { return black_; }

const std::vector<BoardOptimized::Square>& BoardOptimized::coord() const {
    return coord_;
}

BoardOptimized::Mask BoardOptimized::bit(int row, int col) const {
    if (row < 0 || row >= rows_ || col < 0 || col >= cols_) {
        throw std::invalid_argument("square is outside the board");
    }
    const int index = index_[row][col];
    if (index < 0) {
        throw std::invalid_argument("square is not playable");
    }
    return Mask(1) << index;
}

BoardOptimized::Mask BoardOptimized::captureLandings(
    Mask kings, Mask enemies, char side, bool useEnemies) const {
    const std::pair<Mask, Mask> sideMasks = sides(side, enemies, useEnemies);
    const Mask own = sideMasks.first;
    const Mask opposing = sideMasks.second;
    const Mask occupied = own | opposing;
    Mask result = 0;
    Mask sources = own;
    while (sources) {
        const int source = popLowest(sources);
        const bool isKing = (kings & (Mask(1) << source)) != 0;
        const std::array<int, 4>& order = directionOrder(side);
        for (int i = 0; i < directionCount(side, isKing); ++i) {
            const int jumped = neighbor_[order[i]][source];
            if (jumped < 0 || !(opposing & (Mask(1) << jumped))) {
                continue;
            }
            const int landing = neighbor_[order[i]][jumped];
            if (landing >= 0 && !(occupied & (Mask(1) << landing))) {
                result |= Mask(1) << landing;
            }
        }
    }
    return result;
}

BoardOptimized::Mask BoardOptimized::capturers(
    Mask kings, Mask enemies, char side, bool useEnemies) const {
    const std::pair<Mask, Mask> sideMasks = sides(side, enemies, useEnemies);
    const Mask own = sideMasks.first;
    const Mask opposing = sideMasks.second;
    const Mask occupied = own | opposing;
    Mask result = 0;
    Mask sources = own;
    while (sources) {
        const int source = popLowest(sources);
        const bool isKing = (kings & (Mask(1) << source)) != 0;
        const std::array<int, 4>& order = directionOrder(side);
        for (int i = 0; i < directionCount(side, isKing); ++i) {
            const int jumped = neighbor_[order[i]][source];
            if (jumped < 0 || !(opposing & (Mask(1) << jumped))) {
                continue;
            }
            const int landing = neighbor_[order[i]][jumped];
            if (landing >= 0 && !(occupied & (Mask(1) << landing))) {
                result |= Mask(1) << source;
                break;
            }
        }
    }
    return result;
}

BoardOptimized::Mask BoardOptimized::allPossibleMoves(
    Mask kings, Mask enemies, char side, bool useEnemies) const {
    const Mask captures = captureLandings(kings, enemies, side, useEnemies);
    if (captures) {
        return captures;
    }

    const std::pair<Mask, Mask> sideMasks = sides(side, enemies, useEnemies);
    const Mask own = sideMasks.first;
    const Mask occupied = own | sideMasks.second;
    Mask result = 0;
    Mask sources = own;
    while (sources) {
        const int source = popLowest(sources);
        const bool isKing = (kings & (Mask(1) << source)) != 0;
        const std::array<int, 4>& order = directionOrder(side);
        for (int i = 0; i < directionCount(side, isKing); ++i) {
            const int target = neighbor_[order[i]][source];
            if (target >= 0 && !(occupied & (Mask(1) << target))) {
                result |= Mask(1) << target;
            }
        }
    }
    return result;
}

BoardOptimized::MoveGroups BoardOptimized::getAllPossibleMoves(
    Mask kings, Mask enemies, char side, bool useEnemies) const {
    const std::pair<Mask, Mask> sideMasks = sides(side, enemies, useEnemies);
    const Mask own = sideMasks.first;
    const Mask opposing = sideMasks.second;
    const Mask occupied = own | opposing;
    const Mask kingPieces = own & kings;
    const Mask jumpers = capturers(kings, opposing, side, true);
    MoveGroups groups;

    for (int source : scanOrder_) {
        const Mask sourceBit = Mask(1) << source;
        if (!(own & sourceBit)) {
            continue;
        }
        if (jumpers) {
            if (!(jumpers & sourceBit)) {
                continue;
            }
            std::vector<std::uint8_t> path(1, static_cast<std::uint8_t>(source));
            std::vector<std::vector<std::uint8_t>> paths;
            captureChains(
                source, (kingPieces & sourceBit) != 0, opposing,
                occupied & ~sourceBit, path, paths, side);
            std::vector<CompactMove> group;
            group.reserve(paths.size());
            for (const std::vector<std::uint8_t>& squares : paths) {
                group.push_back(CompactMove{squares});
            }
            groups.push_back(std::move(group));
        } else {
            std::vector<CompactMove> group;
            const bool isKing = (kingPieces & sourceBit) != 0;
            const std::array<int, 4>& order = directionOrder(side);
            for (int i = 0; i < directionCount(side, isKing); ++i) {
                const int target = neighbor_[order[i]][source];
                if (target >= 0 && !(occupied & (Mask(1) << target))) {
                    std::vector<std::uint8_t> path;
                    path.push_back(static_cast<std::uint8_t>(source));
                    path.push_back(static_cast<std::uint8_t>(target));
                    group.push_back(CompactMove{path});
                }
            }
            if (!group.empty()) {
                groups.push_back(std::move(group));
            }
        }
    }
    return groups;
}

int BoardOptimized::popLowest(Mask& mask) {
    int index = 0;
    Mask remaining = mask;
    while ((remaining & Mask(1)) == 0) {
        remaining >>= 1;
        ++index;
    }
    mask &= mask - 1;
    return index;
}

void BoardOptimized::pickTransform(int requestedParity) {
    parity_ = requestedParity < 0 ? (rows_ - 1) % 2 : requestedParity;
    if (parity_ != 0 && parity_ != 1) {
        throw std::invalid_argument("parity must be 0, 1, or -1");
    }

    const std::pair<bool, bool> transforms[] = {
        std::make_pair(false, false), std::make_pair(false, true),
        std::make_pair(true, false), std::make_pair(true, true)};
    bool found = false;
    for (std::size_t i = 0; i < sizeof(transforms) / sizeof(transforms[0]); ++i) {
        const bool flip = transforms[i].first;
        const bool mirror = transforms[i].second;
        const int adjusted =
            parity_ + (flip ? rows_ - 1 : 0) + (mirror ? cols_ - 1 : 0);
        if (adjusted % 2 == 0) {
            flipV_ = flip;
            mirror_ = mirror;
            found = true;
            break;
        }
    }
    if (!found) {
        throw std::invalid_argument(
            "playable-square parity cannot be represented on this board");
    }
}

void BoardOptimized::initializeCoordinates() {
    index_.assign(rows_, std::vector<int>(cols_, -1));
    for (std::size_t i = 0; i < neighbor_.size(); ++i) {
        neighbor_[i].fill(-1);
    }

    for (int bitRow = 0; bitRow < rows_; ++bitRow) {
        for (int bitCol = 0; bitCol < cols_; ++bitCol) {
            if ((bitRow + bitCol) % 2 != 0) {
                continue;
            }
            const int square = static_cast<int>(coord_.size());
            const Square coordinate = {
                flipV_ ? rows_ - 1 - bitRow : bitRow,
                mirror_ ? cols_ - 1 - bitCol : bitCol};
            coord_.push_back(coordinate);
            index_[coordinate.row][coordinate.col] = square;
        }
    }
    if (static_cast<int>(coord_.size()) != squares_) {
        throw std::logic_error("internal square count does not match board");
    }

    for (int square = 0; square < squares_; ++square) {
        const Square coordinate = coord_[square];
        for (int direction = 0; direction < 4; ++direction) {
            const std::pair<int, int>& delta = kDirections[direction];
            const int row = coordinate.row + delta.first;
            const int col = coordinate.col + delta.second;
            if (row >= 0 && row < rows_ && col >= 0 && col < cols_) {
                neighbor_[direction][square] = index_[row][col];
            }
        }
    }

    scanOrder_.resize(squares_);
    for (int square = 0; square < squares_; ++square) {
        scanOrder_[square] = square;
    }
    std::sort(scanOrder_.begin(), scanOrder_.end(),
              [this](int left, int right) {
                  const Square& a = coord_[left];
                  const Square& b = coord_[right];
                  return a.row == b.row ? a.col < b.col : a.row < b.row;
              });

    for (int square = 0; square < squares_; ++square) {
        const Square& coordinate = coord_[square];
        if (coordinate.row == 0) {
            crown_[0] |= Mask(1) << square;
        }
        if (coordinate.row == rows_ - 1) {
            crown_[1] |= Mask(1) << square;
        }
    }
}

void BoardOptimized::initializeBoard(int piecesPerSide) {
    if (piecesPerSide < 0) {
        throw std::invalid_argument("pieces per side cannot be negative");
    }
    if (rows_ - 2 * piecesPerSide <= 0 ||
        (cols_ * piecesPerSide) % 2 != 0) {
        throw std::invalid_argument("invalid initial piece configuration");
    }

    const bool staggerBlack =
        ((rows_ % 2 + piecesPerSide % 2) % 2) == 1;
    for (int row = piecesPerSide; row >= 0; --row) {
        const int firstCol = (piecesPerSide - row - 1) % 2;
        for (int col = firstCol; col >= 0 && col < cols_; col += 2) {
            const int whiteRow = rows_ - piecesPerSide + row;
            if (whiteRow >= 0 && whiteRow < rows_ &&
                index_[whiteRow][col] >= 0) {
                white_ |= Mask(1) << index_[whiteRow][col];
            }

            if (!staggerBlack) {
                if (index_[row][col] >= 0) {
                    black_ |= Mask(1) << index_[row][col];
                }
            } else if (row % 2 == 1) {
                if (col - 1 >= 0 && index_[row][col - 1] >= 0) {
                    black_ |= Mask(1) << index_[row][col - 1];
                }
                if (col == cols_ - 2 && cols_ % 2 == 0 &&
                    index_[row][cols_ - 1] >= 0) {
                    black_ |= Mask(1) << index_[row][cols_ - 1];
                }
            } else {
                if (col + 1 < cols_ && index_[row][col + 1] >= 0) {
                    black_ |= Mask(1) << index_[row][col + 1];
                }
                if ((col == cols_ - 1 || col == cols_ - 2) &&
                    piecesPerSide % 2 == 0 && index_[row][0] >= 0) {
                    black_ |= Mask(1) << index_[row][0];
                }
            }
        }
    }
}

std::pair<BoardOptimized::Mask, BoardOptimized::Mask>
BoardOptimized::sides(char side, Mask enemies, bool useEnemies) const {
    if (side != 'W' && side != 'B') {
        throw std::invalid_argument("side must be W or B");
    }
    const Mask own = side == 'W' ? white_ : black_;
    const Mask opposing =
        useEnemies ? enemies : (side == 'W' ? black_ : white_);
    return std::make_pair(own, opposing);
}

BoardOptimized::Mask BoardOptimized::crownMask(char side) const {
    return crown_[side == 'W' ? 0 : 1];
}

CompactMove BoardOptimized::toCompactMove(const Move& move) const {
    if (move.seq.size() < 2) {
        throw std::invalid_argument("move must contain at least two positions");
    }

    CompactMove compact;
    compact.path.reserve(move.seq.size());
    for (const Position& position : move.seq) {
        if (position.x < 0 || position.x >= rows_ ||
            position.y < 0 || position.y >= cols_ ||
            index_[position.x][position.y] < 0) {
            throw std::invalid_argument("move contains a non-playable square");
        }
        compact.path.push_back(
            static_cast<std::uint8_t>(index_[position.x][position.y]));
    }
    return compact;
}

Move BoardOptimized::toInstructorMove(const CompactMove& move) const {
    Move converted;
    converted.seq.reserve(move.path.size());
    for (std::uint8_t square : move.path) {
        if (square >= coord_.size()) {
            throw std::invalid_argument("compact move contains an invalid square");
        }
        const Square& coordinate = coord_[square];
        converted.seq.push_back(Position(coordinate.row, coordinate.col));
    }
    return converted;
}

BoardOptimized::Snapshot BoardOptimized::snapshot() const {
    return {white_, black_, kings_};
}

void BoardOptimized::restore(const Snapshot& snapshot) {
    white_ = snapshot.white;
    black_ = snapshot.black;
    kings_ = snapshot.kings;
}

bool BoardOptimized::applyMove(const CompactMove& move, char side) {
    directionOrder(side);
    if (move.path.size() < 2) {
        throw std::invalid_argument("move must contain at least two squares");
    }

    Mask own = side == 'B' ? black_ : white_;
    Mask opposing = side == 'B' ? white_ : black_;
    Mask kings = kings_;
    bool captured = false;

    for (std::size_t step = 1; step < move.path.size(); ++step) {
        const int source = move.path[step - 1];
        const int target = move.path[step];
        if (source >= squares_ || target >= squares_) {
            throw std::invalid_argument("compact move contains an invalid square");
        }

        const Mask sourceBit = Mask(1) << source;
        const Mask targetBit = Mask(1) << target;
        if (!(own & sourceBit) || ((own | opposing) & targetBit)) {
            throw std::invalid_argument("move source or destination is invalid");
        }

        const Square& from = coord_[source];
        const Square& to = coord_[target];
        const int rowDelta = to.row - from.row;
        const int colDelta = to.col - from.col;
        const int distance = std::abs(rowDelta);
        const bool movingKing = (kings & sourceBit) != 0;
        if (distance != std::abs(colDelta) ||
            (distance != 1 && distance != 2)) {
            throw std::invalid_argument("move must be a diagonal step or jump");
        }
        if (distance == 1) {
            if (move.path.size() != 2 || captured ||
                (!movingKing &&
                 ((side == 'B' && rowDelta < 0) ||
                  (side == 'W' && rowDelta > 0)))) {
                throw std::invalid_argument("piece cannot make this step");
            }
        } else {
            if (!movingKing &&
                ((side == 'B' && rowDelta < 0) ||
                 (side == 'W' && rowDelta > 0))) {
                throw std::invalid_argument("piece cannot jump in this direction");
            }
            const int jumped = index_[(from.row + to.row) / 2]
                                     [(from.col + to.col) / 2];
            if (jumped < 0 || !(opposing & (Mask(1) << jumped))) {
                throw std::invalid_argument("jump does not pass over an opponent");
            }
            opposing &= ~(Mask(1) << jumped);
            kings &= ~(Mask(1) << jumped);
            captured = true;
        }

        own &= ~sourceBit;
        kings &= ~sourceBit;
        const bool crowned =
            !movingKing && (crownMask(side) & targetBit) != 0;
        own |= targetBit;
        if (movingKing || crowned) {
            kings |= targetBit;
        }
        if (crowned && step + 1 < move.path.size()) {
            throw std::invalid_argument("a move cannot continue after crowning");
        }
    }

    if (side == 'B') {
        black_ = own;
        white_ = opposing;
    } else {
        white_ = own;
        black_ = opposing;
    }
    kings_ = kings;
    return captured;
}

void BoardOptimized::captureChains(
    int square, bool king, Mask enemies, Mask occupied,
    std::vector<std::uint8_t>& path,
    std::vector<std::vector<std::uint8_t>>& output,
    char side) const {
    bool extended = false;
    const std::array<int, 4>& order = directionOrder(side);
    for (int i = 0; i < directionCount(side, king); ++i) {
        const int direction = order[i];
        const int jumped = neighbor_[direction][square];
        if (jumped < 0 || !(enemies & (Mask(1) << jumped))) {
            continue;
        }
        const int landing = neighbor_[direction][jumped];
        if (landing < 0 || (occupied & (Mask(1) << landing))) {
            continue;
        }

        extended = true;
        path.push_back(static_cast<std::uint8_t>(landing));
        const bool crowned =
            !king && (crownMask(side) & (Mask(1) << landing));
        if (crowned && crown_ends_chain) {
            output.push_back(path);
        } else {
            captureChains(
                landing, king || crowned, enemies & ~(Mask(1) << jumped),
                occupied, path, output, side);
        }
        path.pop_back();
    }
    if (!extended && path.size() > 1) {
        output.push_back(path);
    }
}

GameState::GameState(int col, int row, int p)
    : board(row, col, p), tieCount(0), tieMax(40) {}

BoardOptimized::MoveGroups GameState::get_possible_moves(int player) const {
    const char side = player == 1 ? 'B' : 'W';
    return board.getAllPossibleMoves(board.kings_, 0, side);
}

void GameState::make_move(const CompactMove& move, int player) {
    if (player != 1 && player != 2) {
        throw std::invalid_argument("player must be 1 or 2");
    }

    undo_history.push_back({board.snapshot(), tieCount});
    try {
        const bool captured = board.applyMove(move, player == 1 ? 'B' : 'W');
        tieCount = captured ? 0 : tieCount + 1;
    } catch (...) {
        undo_history.pop_back();
        throw;
    }
}

void GameState::make_move(const Move& move, int player) {
    make_move(board.toCompactMove(move), player);
}

void GameState::undo_move() {
    if (undo_history.empty()) {
        return;
    }
    const UndoState previous = undo_history.back();
    board.restore(previous.board);
    tieCount = previous.tieCount;
    undo_history.pop_back();
}

const BoardOptimized& GameState::get_board() const {
    return board;
}

Move GameState::to_instructor_move(const CompactMove& move) const {
    return board.toInstructorMove(move);
}

int GameState::get_tie_count() const {
    return tieCount;
}

int GameState::get_tie_max() const {
    return tieMax;
}

bool GameState::get_cached_evaluation(int perspective, double& score) const {
    return position_cache.lookup(board, tieCount, tieMax, perspective, score);
}

void GameState::cache_evaluation(int perspective, double score) {
    position_cache.store(board, tieCount, tieMax, perspective, score);
}

Evaluator::Evaluator(GameState& game_state, int color)
    : game_state(game_state), color(color) {}

double Evaluator::evaluate() {
    double optimizedScore = 0.0;
    if (!game_state.get_cached_evaluation(color, optimizedScore)) {
        optimizedScore = compositeScore(
            game_state.get_board(), game_state.get_tie_count(),
            game_state.get_tie_max(), color);
        game_state.cache_evaluation(color, optimizedScore);
    }
    return optimizedScore;
}

double Evaluator::evaluate_material() {
    return materialScore(game_state.get_board(), color);
}

double Evaluator::evaluate_win() {
    return winScore(
        game_state.get_board(), game_state.get_tie_count(),
        game_state.get_tie_max(), color);
}

double Evaluator::evaluate_advancement() {
    return advancementScore(game_state.get_board(), color);
}
double Evaluator::evaluate_center_control() {
    return centerControlScore(game_state.get_board(), color);
}
double Evaluator::evaluate_mobility() {
    return mobilityScore(game_state.get_board(), color);
}
double Evaluator::evaluate_king_potential() {
    return kingPotentialScore(game_state.get_board(), color);
}

MCTSNode::MCTSNode(const CompactMove& move, MCTSNode* parent, int player)
    : move(move), parent(parent), player(player), expanded(false),
      visits(0), wins(0.0) {}

double MCTSNode::uct(double exploration) const {
    return wins / visits +
           exploration * sqrt(log(static_cast<double>(parent->visits)) / visits);
}

SearchEngine::SearchEngine(GameState& game_state, Evaluator& evaluator,
                           int color)
    : game_state(game_state), evaluator(evaluator), color(color), node_count(0),
      time_limit(3.0), exploration(1.4), rollout_limit(50) {
    opponent[1] = 2;
    opponent[2] = 1;
}

pair<CompactMove, double> SearchEngine::search_root(bool& found_move) {
    node_count = 0;
    MCTSNode root(CompactMove(), nullptr, opponent[color]);
    auto start = chrono::steady_clock::now();

    while (chrono::duration<double>(chrono::steady_clock::now() - start).count() < time_limit) {
        ++node_count;
        int moves_made = 0;
        MCTSNode* node = select(&root, moves_made);
        node = expand(node, moves_made);
        double result = rollout(opponent[node->player]);
        backpropagate(node, result);
        for (int i = 0; i < moves_made; ++i) {
            game_state.undo_move();
        }
        if (root.expanded && root.untried.empty() && root.children.size() == 1) {
            break;
        }
    }

    MCTSNode* best = nullptr;
    for (auto& child : root.children) {
        if (best == nullptr || child->visits > best->visits) {
            best = child.get();
        }
    }
    if (best == nullptr) {
        found_move = false;
        return {CompactMove(), 0.0};
    }
    found_move = true;
    return {best->move, best->wins / best->visits};
}

MCTSNode* SearchEngine::select(MCTSNode* node, int& moves_made) {
    while (node->expanded && node->untried.empty() && !node->children.empty()) {
        MCTSNode* best = nullptr;
        double best_score = -numeric_limits<double>::infinity();
        for (auto& child : node->children) {
            double score = child->uct(exploration);
            if (score > best_score) {
                best_score = score;
                best = child.get();
            }
        }
        node = best;
        game_state.make_move(node->move, node->player);
        ++moves_made;
    }
    return node;
}

MCTSNode* SearchEngine::expand(MCTSNode* node, int& moves_made) {
    int to_move = opponent[node->player];
    if (!node->expanded) {
        node->untried = flatten_moves(game_state.get_possible_moves(to_move));
        node->expanded = true;
    }
    if (node->untried.empty()) {
        return node;
    }
    int index = rand() % node->untried.size();
    CompactMove move = node->untried[index];
    node->untried.erase(node->untried.begin() + index);
    game_state.make_move(move, to_move);
    ++moves_made;
    node->children.push_back(unique_ptr<MCTSNode>(new MCTSNode(move, node, to_move)));
    return node->children.back().get();
}

double SearchEngine::rollout(int player) {
    int moves_made = 0;
    double result = -1.0;
    for (int step = 0; step < rollout_limit; ++step) {
        vector<CompactMove> moves = flatten_moves(game_state.get_possible_moves(player));
        if (moves.empty()) {
            result = player == color ? 0.0 : 1.0;
            break;
        }
        game_state.make_move(moves[rand() % moves.size()], player);
        ++moves_made;
        player = opponent[player];
    }
    if (result < 0.0) {
        result = 1.0 / (1.0 + exp(-evaluator.evaluate()));
    }
    for (int i = 0; i < moves_made; ++i) {
        game_state.undo_move();
    }
    return result;
}

void SearchEngine::backpropagate(MCTSNode* node, double result) {
    while (node != nullptr) {
        ++node->visits;
        node->wins += node->player == color ? result : 1.0 - result;
        node = node->parent;
    }
}

vector<CompactMove> flatten_moves(
    const BoardOptimized::MoveGroups& moves) {
    vector<CompactMove> flattened;
    for (const vector<CompactMove>& piece_moves : moves) {
        flattened.insert(flattened.end(), piece_moves.begin(), piece_moves.end());
    }
    return flattened;
}

StudentAI::StudentAI(int col, int row, int p)
    : AI(col, row, p), game_state(col, row, p), color(2),
      opponent{0, 2, 1}, depth(8), evaluator(game_state, color),
      search_engine(game_state, evaluator, color) {
    player = color;
}

Move StudentAI::GetMove(Move move) {
    if (!move.seq.empty()) {
        game_state.make_move(move, opponent[color]);
    } else {
        color = 1;
        evaluator.color = color;
        search_engine.color = color;
    }
    search_engine.color = color;
    bool found_move = false;
    auto result = search_engine.search_root(found_move);
    if (!found_move) {
        throw runtime_error("No legal move is available");
    }
    game_state.make_move(result.first, color);
    return game_state.to_instructor_move(result.first);
}
