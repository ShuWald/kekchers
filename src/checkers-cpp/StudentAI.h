#ifndef STUDENTAI_H
#define STUDENTAI_H
#include "AI.h"
#include "Board.h"
#include <array>
#include <cstdint>
#include <utility>
#include <memory>
#include <unordered_map>
#include <vector>

#pragma once

    // The following part should be completed by students.
    // Students can modify anything except the class name and exisiting functions and varibles.

    struct CompactMove
    {
        std::vector<std::uint8_t> path;
    };

    class BoardOptimized;

    class PositionCache
    {
        std::unordered_map<std::uint64_t, double> evaluations_;
        std::uint64_t hashPosition(
            const BoardOptimized& board, int tieCount, int tieMax,
            int perspective) const;

    public:
        bool lookup(
            const BoardOptimized& board, int tieCount, int tieMax,
            int perspective, double& score) const;
        void store(
            const BoardOptimized& board, int tieCount, int tieMax,
            int perspective, double score);
};

class BoardOptimized
{
public:
    typedef std::uint64_t Bitboard;
    typedef Bitboard Mask;

    struct Square
    {
        int row;
        int col;
    };

    struct Snapshot
    {
        Mask white;
        Mask black;
        Mask kings;
    };

    typedef std::vector<std::vector<CompactMove>> MoveGroups;

    BoardOptimized(int rows, int cols, int piecesPerSide = 0, int parity = -1);

    int rows() const;
    int cols() const;
    int parity() const;
    Mask white() const;
    Mask black() const;
    const std::vector<Square>& coord() const;
    Mask bit(int row, int col) const;
    Mask captureLandings(
        Mask kings = 0, Mask enemies = 0, char side = 'W',
        bool useEnemies = false) const;
    Mask capturers(
        Mask kings = 0, Mask enemies = 0, char side = 'W',
        bool useEnemies = false) const;
    Mask allPossibleMoves(
        Mask kings = 0, Mask enemies = 0, char side = 'W',
        bool useEnemies = false) const;
    MoveGroups getAllPossibleMoves(
        Mask kings = 0, Mask enemies = 0, char side = 'W',
        bool useEnemies = false) const;
    CompactMove toCompactMove(const Move& move) const;
    Move toInstructorMove(const CompactMove& move) const;
    Snapshot snapshot() const;
    void restore(const Snapshot& snapshot);
    bool applyMove(const CompactMove& move, char side);

    bool crown_ends_chain;
    Mask kings_;

private:
    int rows_;
    int cols_;
    int squares_;
    int parity_;
    bool flipV_;
    bool mirror_;
    Mask white_;
    Mask black_;
    Mask full_;
    std::vector<Square> coord_;
    std::vector<std::vector<int>> index_;
    std::array<std::array<int, 64>, 4> neighbor_;
    std::vector<int> scanOrder_;
    std::array<Mask, 2> crown_;

    static int popLowest(Mask& mask);
    void pickTransform(int requestedParity);
    void initializeCoordinates();
    void initializeBoard(int piecesPerSide);
    std::pair<Mask, Mask> sides(char side, Mask enemies, bool useEnemies) const;
    Mask crownMask(char side) const;
    void captureChains(
        int square, bool king, Mask enemies, Mask occupied,
        std::vector<std::uint8_t>& path,
        std::vector<std::vector<std::uint8_t>>& output,
        char side) const;
};

class GameState
{
    struct UndoState
    {
        BoardOptimized::Snapshot board;
        int tieCount;
    };

    BoardOptimized board;
    PositionCache position_cache;
    int tieCount;
    int tieMax;
    std::vector<UndoState> undo_history;

public:
    GameState(int col, int row, int p);
    BoardOptimized::MoveGroups get_possible_moves(int player) const;
    void make_move(const CompactMove& move, int player);
    void make_move(const Move& move, int player);
    void undo_move();
    const BoardOptimized& get_board() const;
    Move to_instructor_move(const CompactMove& move) const;
    int get_tie_count() const;
    int get_tie_max() const;
    bool get_cached_evaluation(int perspective, double& score) const;
    void cache_evaluation(int perspective, double score);
};

class Evaluator
{
public:
    GameState &game_state;
    int color; // 1 for black, 2 for white
    Evaluator(GameState &game_state, int color);
    double evaluate();
    double evaluate_material();
    double evaluate_win();
    // A bunch of other possible evaluation functions we could use in the future
    double evaluate_advancement();
    double evaluate_center_control();
    double evaluate_mobility();
    double evaluate_king_potential();
};

struct MCTSNode
{
    CompactMove move; // move that led to this node
    MCTSNode *parent;
    int player; // player who made move
    vector<unique_ptr<MCTSNode>> children;
    vector<CompactMove> untried; // legal moves not yet expanded
    bool expanded;        // true once untried has been filled
    int visits;
    double wins; // total reward from players perspective
    MCTSNode(const CompactMove &move, MCTSNode *parent, int player);
    double uct(double exploration) const;
};

vector<CompactMove> flatten_moves(const BoardOptimized::MoveGroups& moves);

class SearchEngine
{
public:
    GameState &game_state;
    Evaluator &evaluator;
    int color;
    int opponent[3];
    int node_count;     // MCTS iterations in the last search
    double time_limit;  // seconds per move
    double exploration; // UCT exploration constant
    int rollout_limit;  // max moves per rollout before evaluating
    SearchEngine(GameState &game_state, Evaluator &evaluator, int color);
    pair<CompactMove, double> search_root(bool &found_move);
    MCTSNode *select(MCTSNode *node, int &moves_made);
    MCTSNode *expand(MCTSNode *node, int &moves_made);
    double rollout(int player);
    void backpropagate(MCTSNode *node, double result);
};

class StudentAI : public AI
{
public:
    GameState game_state;
    int color;
    int opponent[3];
    int depth;
    Evaluator evaluator;
    SearchEngine search_engine;
    StudentAI(int col, int row, int p);
    virtual Move GetMove(Move board);
};

#endif // STUDENTAI_H