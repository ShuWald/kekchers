#include "StudentAI.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>

GameState::GameState(int col, int row, int p) : board(col, row, p) {
    board.initializeGame();
}

vector<vector<Move>> GameState::get_possible_moves(int player) {
    return board.getAllPossibleMoves(player);
}

void GameState::make_move(const Move& move, int player) {
    board.makeMove(move, player);
}

void GameState::undo_move() {
    board.Undo();
}

Board& GameState::get_board() {
    return board;
}

//PositionCache::PositionCache() {}

Evaluator::Evaluator(GameState& game_state, int color)
    : game_state(game_state), color(color) {}

double Evaluator::evaluate() {
    // Need to update logic
    const string my_color = color == 1 ? "B" : "W";
    double score = 0.0;
    Board& current_board = game_state.get_board();
    for (const auto& row : current_board.board) {
        for (const Checker& checker : row) {
            if (checker.color == ".") {
                continue;
            }
            const double value = checker.isKing ? 2.0 : 1.0;
            score += checker.color == my_color ? value : -value;
        }
    }
    return score;
}

double Evaluator::cheap_evaluate() {
    // Quick evaluation for non-leaf nodes
    // Used to sort nodes to make pruning more likely
    return 0.0;
}

double Evaluator::deep_evaluate(double cheap_score) {
    // Deeper evaluation at leaf nodes to fully evaluate position
    // Future optimization: reuse cheap_score
    (void)cheap_score;
    return evaluate();
}

double Evaluator::evaluate_material() {
    // What evaluate() currently does
    return 0.0;
}

double Evaluator::evaluate_win() {
    // Desperately needed
    return 0.0;
}

// A bunch of other possible evaluation functions we could use in the future
double Evaluator::evaluate_advancement() { return 0.0; }
double Evaluator::evaluate_center_control() { return 0.0; }
double Evaluator::evaluate_mobility() { return 0.0; }
double Evaluator::evaluate_piece_safety() { return 0.0; }
double Evaluator::evaluate_king_potential() { return 0.0; }

MCTSNode::MCTSNode(const Move& move, MCTSNode* parent, int player)
    : move(move), parent(parent), player(player), expanded(false),
      visits(0), wins(0.0) {}

double MCTSNode::uct(double exploration) const {
    // Exploitation (average reward) + exploration (bonus for rarely visited nodes)
    return wins / visits +
           exploration * sqrt(log(static_cast<double>(parent->visits)) / visits);
}

SearchEngine::SearchEngine(GameState& game_state, Evaluator& evaluator,
                           PositionCache& position_cache, int color)
    : game_state(game_state), evaluator(evaluator),
      position_cache(position_cache), color(color), node_count(0),
      time_limit(1.0), exploration(1.4), rollout_limit(30) {
    opponent[1] = 2;
    opponent[2] = 1;
}

pair<Move, double> SearchEngine::search_root(bool& found_move) {
    // MCTS: repeat selection, expansion, simulation, backpropagation until time runs out
    node_count = 0;
    // Root is the position after the opponent's last move, so the opponent "moved into" it
    MCTSNode root(Move(), nullptr, opponent[color]);
    auto start = chrono::steady_clock::now();

    while (chrono::duration<double>(chrono::steady_clock::now() - start).count() < time_limit) {
        ++node_count;
        int moves_made = 0;
        MCTSNode* node = select(&root, moves_made);
        node = expand(node, moves_made);
        double result = rollout(opponent[node->player]);
        backpropagate(node, result);
        // Return the board to the real position
        for (int i = 0; i < moves_made; ++i) {
            game_state.undo_move();
        }
        // Only one legal move: no need to keep searching
        if (root.expanded && root.untried.empty() && root.children.size() == 1) {
            break;
        }
    }

    // Choose the most-visited child (more robust than highest average)
    MCTSNode* best = nullptr;
    for (auto& child : root.children) {
        if (best == nullptr || child->visits > best->visits) {
            best = child.get();
        }
    }
    if (best == nullptr) {
        found_move = false;
        return {Move(), 0.0};
    }
    found_move = true;
    return {best->move, best->wins / best->visits};
}

MCTSNode* SearchEngine::select(MCTSNode* node, int& moves_made) {
    // Walk down while the node is fully expanded, picking the best UCT child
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
    // Add one new child for an untried move
    int to_move = opponent[node->player];
    if (!node->expanded) {
        node->untried = order_moves(game_state.get_possible_moves(to_move));
        node->expanded = true;
    }
    if (node->untried.empty()) {
        return node; // terminal position
    }
    int index = rand() % node->untried.size();
    Move move = node->untried[index];
    node->untried.erase(node->untried.begin() + index);
    game_state.make_move(move, to_move);
    ++moves_made;
    node->children.push_back(unique_ptr<MCTSNode>(new MCTSNode(move, node, to_move)));
    return node->children.back().get();
}

double SearchEngine::rollout(int player) {
    // Play random moves, then score the position; returns a value in [0, 1] for `color`
    int moves_made = 0;
    double result = -1.0;
    for (int step = 0; step < rollout_limit; ++step) {
        vector<Move> moves = order_moves(game_state.get_possible_moves(player));
        if (moves.empty()) {
            // Side to move has no moves and loses
            result = player == color ? 0.0 : 1.0;
            break;
        }
        game_state.make_move(moves[rand() % moves.size()], player);
        ++moves_made;
        player = opponent[player];
    }
    if (result < 0.0) {
        // Map material lead to (0, 1): equal = 0.5
        result = 1.0 / (1.0 + exp(-evaluator.deep_evaluate()));
    }
    for (int i = 0; i < moves_made; ++i) {
        game_state.undo_move();
    }
    return result;
}

void SearchEngine::backpropagate(MCTSNode* node, double result) {
    // Credit each node from the perspective of the player who moved into it
    while (node != nullptr) {
        ++node->visits;
        node->wins += node->player == color ? result : 1.0 - result;
        node = node->parent;
    }
}

// Improve search by ordering moves based on cheap evaluation/heuristics
vector<Move> SearchEngine::order_moves(const vector<vector<Move>>& moves) {
    return flatten_moves(moves);
}

// Convert moves to a list for easier sorting (order_moves)
vector<Move> SearchEngine::flatten_moves(const vector<vector<Move>>& moves) {
    vector<Move> flattened;
    for (const vector<Move>& piece_moves : moves) {
        flattened.insert(flattened.end(), piece_moves.begin(), piece_moves.end());
    }
    return flattened;
}

IterativeDeepening::IterativeDeepening(SearchEngine& search_engine, int max_depth)
    : search_engine(search_engine), max_depth(max_depth), current_depth(0),
      has_best_move(false), best_score(-numeric_limits<double>::infinity()) {}

// For now literally just a pass through function
pair<Move, double> IterativeDeepening::search(int max_depth, bool& found_move) {
    this->max_depth = max_depth;
    current_depth = max_depth;

    // Pass through to the MCTS search root
    auto result = search_engine.search_root(found_move);
    best_move = result.first;
    best_score = result.second;
    has_best_move = found_move;

    // Stores the best move and scores for depths (pass through for now)
    search_history.push_back({current_depth, {best_move, best_score}});
    return result;
}

BetterBoard::BetterBoard(int col, int row, Board* source) : col(col), row(row) {
    if (source == nullptr) {
        board.assign(row, vector<int>(col, 0));
    } else {
        to_board(*source);
    }
    // Later optimization (would require appropriate move-inference)
    // self.board = [[0 for _ in range((col + 1) // 2)] for _ in range(row)]
}

void BetterBoard::to_board(Board& source) {
    // Convert Board to BetterBoard
    (void)source;
}

BoardOptimized::BoardOptimized(int col, int row, int p) : col(col), row(row), p(p) {}

StudentAI::StudentAI(int col, int row, int p)
    : AI(col, row, p), board(col, row, p), game_state(col, row, p), color(2),
      opponent{0, 2, 1}, depth(8), evaluator(game_state, color),
      search_engine(game_state, evaluator, position_cache, color),
      iterative_deepening(search_engine, depth) {
    board.initializeGame();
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
    iterative_deepening.max_depth = depth;
    bool found_move = false;
    auto result = iterative_deepening.search(depth, found_move);
    if (!found_move) {
        throw runtime_error("No legal move is available");
    }
    game_state.make_move(result.first, color);
    return result.first;
}