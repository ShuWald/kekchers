#ifndef STUDENTAI_H
#define STUDENTAI_H
#include "AI.h"
#include "Board.h"
#include <array>
#include <cstdint>
#include <utility>
#include <memory>
#include <vector>

#pragma once

    // The following part should be completed by students.
    // Students can modify anything except the class name and exisiting functions and varibles.

    class PositionCache
{
    // Future storage for position metadata
    // Uses provided keys, does not own complete board states.
public:
    PositionCache() = default;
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

    struct Piece
    {
        char color;
        int row;
        int col;
        bool king;
    };

    typedef std::vector<std::vector<Move>> MoveGroups;

    BoardOptimized(int rows, int cols, int piecesPerSide = 0, int parity = -1);
    static BoardOptimized fromPieces(
        int rows, int cols, const std::vector<Piece>& pieces, int parity);

    int rows() const;
    int cols() const;
    int parity() const;
    Mask white() const;
    Mask black() const;
    Mask full() const;
    const std::vector<Square>& coord() const;
    Mask bit(int row, int col) const;
    std::pair<Mask, Mask> edgeMasks() const;
    Mask movement(Mask pieces, bool king = false) const;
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
    std::array<int, 64> bitRow_;
    std::array<int, 64> bitCol_;
    std::array<std::array<int, 64>, 4> neighbor_;
    std::vector<int> scanOrder_;
    std::array<Mask, 2> crown_;

    static int popLowest(Mask& mask);
    void pickTransform(int requestedParity);
    void initializeCoordinates();
    void initializeBoard(int piecesPerSide);
    Mask shiftBitLayout(Mask pieces, int rowDirection) const;
    std::pair<Mask, Mask> sides(char side, Mask enemies, bool useEnemies) const;
    Mask crownMask(char side) const;
    Move makeMove(const std::vector<int>& path) const;
    void captureChains(
        int square, bool king, Mask enemies, Mask occupied,
        std::vector<int>& path, std::vector<std::vector<int>>& output,
        char side) const;
};

class GameState
{
    Board board;

public:
    GameState(int col, int row, int p);
    vector<vector<Move>> get_possible_moves(int player);
    void make_move(const Move &move, int player);
    void undo_move();
    Board &get_board();
};

class Evaluator
{
public:
    GameState &game_state;
    int color; // 1 for black, 2 for white
    Evaluator(GameState &game_state, int color);
    double evaluate();
    double cheap_evaluate();
    double deep_evaluate(double cheap_score = 0.0);
    double evaluate_material();
    double evaluate_win();
    // A bunch of other possible evaluation functions we could use in the future
    double evaluate_advancement();
    double evaluate_center_control();
    double evaluate_mobility();
    double evaluate_piece_safety();
    double evaluate_king_potential();
};

struct MCTSNode
{
    Move move; // move that led to this node
    MCTSNode *parent;
    int player; // player who made move
    vector<unique_ptr<MCTSNode>> children;
    vector<Move> untried; // legal moves not yet expanded
    bool expanded;        // true once untried has been filled
    int visits;
    double wins; // total reward from players perspective
    MCTSNode(const Move &move, MCTSNode *parent, int player);
    double uct(double exploration) const;
};

class SearchEngine
{
public:
    GameState &game_state;
    Evaluator &evaluator;
    PositionCache &position_cache;
    int color;
    int opponent[3];
    int node_count;     // MCTS iterations in the last search
    double time_limit;  // seconds per move
    double exploration; // UCT exploration constant
    int rollout_limit;  // max moves per rollout before evaluating
    SearchEngine(GameState &game_state, Evaluator &evaluator,
                 PositionCache &position_cache, int color);
    pair<Move, double> search_root(bool &found_move);
    MCTSNode *select(MCTSNode *node, int &moves_made);
    MCTSNode *expand(MCTSNode *node, int &moves_made);
    double rollout(int player);
    void backpropagate(MCTSNode *node, double result);
    // Improve search by ordering moves based on cheap evaluation/heuristics
    vector<Move> order_moves(const vector<vector<Move>> &moves);
    // Convert moves to a list for easier sorting (order_moves)
    vector<Move> flatten_moves(const vector<vector<Move>> &moves);
};

class IterativeDeepening
{
public:
    SearchEngine &search_engine;
    int max_depth;
    int current_depth;
    Move best_move;
    bool has_best_move;
    double best_score;
    vector<pair<int, pair<Move, double>>> search_history;
    IterativeDeepening(SearchEngine &search_engine, int max_depth);
    // For now literally just a pass through function
    pair<Move, double> search(int max_depth, bool &found_move);
};

class StudentAI : public AI
{
public:
    Board board;
    GameState game_state;
    int color;
    int opponent[3];
    int depth;
    Evaluator evaluator;
    PositionCache position_cache;
    SearchEngine search_engine;
    IterativeDeepening iterative_deepening;
    StudentAI(int col, int row, int p);
    virtual Move GetMove(Move board);
};

#endif // STUDENTAI_H