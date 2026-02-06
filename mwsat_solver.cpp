#include <iostream>
#include <vector>
#include <fstream>
#include <sstream>
#include <string>
#include <cmath>
#include <algorithm>
#include <random>
#include <limits>
#include <iomanip>
#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;

// Configuration Structure
struct SolverConfig {
    // Initial probability of accepting a bad move at T_0 (e.g., 0.5 = 50%)
    double initial_acceptance_prob; 
    
    // Cooling rate: T_new = T_old * cooling_rate (e.g., 0.95 to 0.99)
    double cooling_rate;            
    
    // Equilibrium coefficient: Inner loop steps = num_vars * equilibrium_coeff
    int equilibrium_coeff;          
    
    // Neighbor generation mode: 
    // 0 = Pure Random
    // 1 = Focused (Prioritize variables in UNSAT clauses)
    int neighbor_mode;              
    
    // Probability to use Focused strategy in Mode 1 (if UNSAT exists), 1.0 = always
    double neighbor_prob; 

    // Minimum temperature to stop
    double min_temp;

    // Frozen logic: Stop if no improvement for this many temperature steps
    int max_frozen_steps;
};

// Problem Instance Data
struct Instance {
    int num_vars;
    int num_clauses;
    std::vector<long long> weights;           // Weights of variables (index 0 corresponds to var 1)
    std::vector<std::vector<int>> clauses;    // Clauses as vector of literals
    std::vector<std::vector<int>> var_in_clauses_map; // Map: var_index -> list of clause indices it appears in
    long long sum_all_weights;                // Max possible weight (for penalty calculation)

    // For reporting
    std::string filename;
};

// Solution State
struct State {
    std::vector<bool> assignment;   // Current truth values
    std::vector<int> sat_lit_count; // How many literals make clause[i] true?
    int unsat_clause_count;         // Total number of UNSAT clauses
    long long current_weight;       // Sum of weights of TRUE variables
    double energy;                  // Objective function value (lower is better)
};

// Result Structure
struct RunResult {
    int unsat;
    long long weight;
    long long iterations;
    double time_ms;
};

class MWSATSolver {
private:
    Instance instance;
    SolverConfig config;
    std::mt19937 rng;
    long long penalty_factor; // Heavy penalty for UNSAT ( > sum_all_weights)

public:
    MWSATSolver(const Instance& inst, const SolverConfig& conf, int seed) 
        : instance(inst), config(conf) {
        rng.seed(seed);
        // Penalty must be large enough so that ANY satisfied assignment is better than ANY unsatisfied one.
        penalty_factor = instance.sum_all_weights + 1;
    }

    // Core Logic: Initialize State
    State initialize_state() {
        State s;
        s.assignment.resize(instance.num_vars);
        s.sat_lit_count.assign(instance.num_clauses, 0);
        s.unsat_clause_count = 0;
        s.current_weight = 0;

        // Random assignment
        std::uniform_int_distribution<int> dist(0, 1);
        for (int i = 0; i < instance.num_vars; ++i) {
            s.assignment[i] = dist(rng);
            if (s.assignment[i]) {
                s.current_weight += instance.weights[i];
            }
        }

        // Calculate initial SAT counts (full scan - done only once)
        for (int c = 0; c < instance.num_clauses; ++c) {
            for (int lit : instance.clauses[c]) {
                int var_idx = std::abs(lit) - 1;
                bool is_pos = (lit > 0);
                if (s.assignment[var_idx] == is_pos) {
                    s.sat_lit_count[c]++;
                }
            }
            if (s.sat_lit_count[c] == 0) s.unsat_clause_count++;
        }

        s.energy = calculate_energy(s.unsat_clause_count, s.current_weight);
        return s;
    }

    // Core Logic: Energy Function
    // Energy = (Penalty * Unsat_Count) + (Max_Weight - Current_Weight)
    // We want to minimize Energy: get as few UNSAT clauses as possible, then maximize weight.
    double calculate_energy(int unsat_count, long long weight) {
        return (double)unsat_count * penalty_factor + (instance.sum_all_weights - weight);
    }

    // Core Logic: Flip & Delta Evaluation
    // Efficiently updates the state when variable 'var_idx' is flipped.
    // Returns the change in energy (delta).
    double flip_variable(State& s, int var_idx) {
        double old_energy = s.energy;
        bool going_to_be = !s.assignment[var_idx];
        
        // 1. Update Weight
        if (going_to_be) s.current_weight += instance.weights[var_idx];
        else             s.current_weight -= instance.weights[var_idx];

        // 2. Update Clauses (Delta logic)
        // We only check clauses where this variable appears
        const auto& clauses_to_check = instance.var_in_clauses_map[var_idx];
        
        for (int c_idx : clauses_to_check) {
            // Find the literal in this clause corresponding to var_idx
            // (We could precompute this too for speed, but search in small clause is fast enough)
            int literal = 0;
            for(int l : instance.clauses[c_idx]) {
                if (std::abs(l) - 1 == var_idx) {
                    literal = l;
                    break;
                }
            }

            bool is_pos_lit = (literal > 0);
            
            // If variable becomes TRUE:
            //   Positive literal becomes True -> sat_count increases
            //   Negative literal becomes False -> sat_count decreases
            
            if (going_to_be) { 
                if (is_pos_lit) {
                    if (s.sat_lit_count[c_idx] == 0) s.unsat_clause_count--; // Was UNSAT, now SAT
                    s.sat_lit_count[c_idx]++;
                } else {
                    s.sat_lit_count[c_idx]--;
                    if (s.sat_lit_count[c_idx] == 0) s.unsat_clause_count++; // Was SAT, now UNSAT
                }
            } 
            // If variable becomes FALSE:
            else { 
                if (!is_pos_lit) {
                    if (s.sat_lit_count[c_idx] == 0) s.unsat_clause_count--;
                    s.sat_lit_count[c_idx]++;
                } else {
                    s.sat_lit_count[c_idx]--;
                    if (s.sat_lit_count[c_idx] == 0) s.unsat_clause_count++;
                }
            }
        }

        s.assignment[var_idx] = going_to_be;
        s.energy = calculate_energy(s.unsat_clause_count, s.current_weight);
        
        return s.energy - old_energy;
    }

    // Helper: Get Neighbor
    int pick_variable(const State& s) {
        if (config.neighbor_mode == 0) {
            // Mode 0: Pure Random
            std::uniform_int_distribution<int> dist(0, instance.num_vars - 1);
            return dist(rng);
        } else {
            // Mode 1: Focused Heuristic
            // Check if we have UNSAT clauses
            bool use_focused = false;
            
            if (s.unsat_clause_count > 0) {
                // Probabilistic decision: Pick from UNSAT with probability 'neighbor_prob'
                std::uniform_real_distribution<double> p_dist(0.0, 1.0);
                if (p_dist(rng) < config.neighbor_prob) {
                    use_focused = true;
                }
            }

            if (use_focused) {
                // Collect UNSAT clauses indices
                std::vector<int> unsat_indices;
                for(int i=0; i<instance.num_clauses; ++i) 
                    if(s.sat_lit_count[i] == 0) unsat_indices.push_back(i);
                
                // Safety check (should not happen if unsat_count > 0)
                if (unsat_indices.empty()) {
                    std::uniform_int_distribution<int> dist(0, instance.num_vars - 1);
                    return dist(rng);
                }

                std::uniform_int_distribution<int> c_dist(0, unsat_indices.size() - 1);
                int c_idx = unsat_indices[c_dist(rng)];
                
                // Pick random var from this clause
                const auto& cl = instance.clauses[c_idx];
                std::uniform_int_distribution<int> v_dist(0, cl.size() - 1);
                return std::abs(cl[v_dist(rng)]) - 1;
            } else {
                // Random walk if all clauses are satisfied or by probability
                std::uniform_int_distribution<int> dist(0, instance.num_vars - 1);
                return dist(rng);
            }
        }
    }

    // Adaptive Initialization
    double calculate_initial_temperature(State& current_state) {
        double avg_pos_delta = 0;
        int count = 0;
        State temp_state = current_state; // Copy to not mess up main state

        // Perform random walks to gauge the landscape
        for (int i = 0; i < 100; ++i) {
            int var_idx = std::uniform_int_distribution<int>(0, instance.num_vars - 1)(rng);
            double delta = flip_variable(temp_state, var_idx);
            if (delta > 0) {
                avg_pos_delta += delta;
                count++;
            }
        }

        if (count == 0) return 4000.0; // Fallback if no positive deltas found, 4000 is arbitrary high temp

        avg_pos_delta /= count;

        // Formula: T = -delta / ln(P_start)
        return -avg_pos_delta / std::log(config.initial_acceptance_prob);
    }

    // Main Algorithm Loop
    RunResult solve() {

        auto start_time = std::chrono::high_resolution_clock::now();

        State current = initialize_state();
        State best = current;

        // Auto-tuning T0
        double temp = calculate_initial_temperature(current);
        
        int inner_loop_steps = instance.num_vars * config.equilibrium_coeff;
        int frozen_counter = 0;
        long long total_iterations = 0;


        // Measurement loop
        while (temp > config.min_temp) {
            bool improved_in_this_temp = false;

            for (int i = 0; i < inner_loop_steps; ++i) {
                total_iterations++;

                int var_idx = pick_variable(current);
                
                double delta = flip_variable(current, var_idx);

                bool accept = false;
                if (delta <= 0) {
                    accept = true;
                } else {
                    std::uniform_real_distribution<double> prob_dist(0.0, 1.0);
                    if (prob_dist(rng) < std::exp(-delta / temp)) {
                        accept = true;
                    }
                }

                if (accept) {
                    if (current.energy < best.energy) {
                        best = current;
                        improved_in_this_temp = true;
                    }
                } else {
                    flip_variable(current, var_idx); // Revert
                }
            }

            // Cooling
            temp *= config.cooling_rate;
            
            // Check for freezing (no improvement for N steps)
            if (!improved_in_this_temp) frozen_counter++;
            else frozen_counter = 0;

            // Early stopping if frozen
            if (frozen_counter >= config.max_frozen_steps) break;
        }
        
        auto end_time = std::chrono::high_resolution_clock::now();
        double time_ms = std::chrono::duration<double, std::milli>(end_time - start_time).count();
        // Return results
        return { best.unsat_clause_count, best.current_weight, total_iterations, time_ms };
    }
};

// File Parser
Instance load_instance(const std::string& filepath) {
    Instance inst;
    inst.filename = fs::path(filepath).filename().string();
    inst.sum_all_weights = 0;
    std::ifstream infile(filepath);
    
    if (!infile.good()) {
        std::cerr << "Error opening file: " << filepath << "\n";
        exit(1);
    }

    std::string line, token;

    while (std::getline(infile, line)) {
        if (line.empty() || line[0] == 'c') continue;

        std::stringstream ss(line);
        ss >> token;

        if (token == "p") {
            std::string type;
            ss >> type >> inst.num_vars >> inst.num_clauses;
            inst.var_in_clauses_map.resize(inst.num_vars);
        } else if (token == "w") {
            int w;
            while (ss >> w && w != 0) {
                inst.weights.push_back(w);
                inst.sum_all_weights += w;
            }
        } else {
            std::vector<int> clause;
            try {
                int lit = std::stoi(token); 
                clause.push_back(lit);
                int l;
                while (ss >> l && l != 0) clause.push_back(l);
                
                int clause_idx = inst.clauses.size();
                for(int literal : clause) {
                    inst.var_in_clauses_map[std::abs(literal) - 1].push_back(clause_idx);
                }
                inst.clauses.push_back(clause);
            } catch (...) {}
        }
    }
    return inst;
}

int main(int argc, char* argv[]) {
    // Expect 1 argument: the directory path
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <directory_path>" << std::endl;
        return 1;
    }

    std::string target_dir = argv[1];
    
    if (!fs::exists(target_dir) || !fs::is_directory(target_dir)) {
        std::cerr << "Error: Directory " << target_dir << " not found." << std::endl;
        return 1;
    }

    // FINAL CONFIGURATION
    SolverConfig config;
    config.initial_acceptance_prob = 0.1; 
    config.cooling_rate = 0.99;           
    config.equilibrium_coeff = 100;       
    config.neighbor_mode = 1;             
    config.neighbor_prob = 0.5;           
    config.max_frozen_steps = 20;         
    config.min_temp = 0.01;

    // Number of runs per instance
    int runs_per_instance = 100;

    // Random Device for True Random Seeds
    std::random_device rd;

    // Output Header
    std::cout << "File,RunID,Seed,Unsat,Weight,Time,Iter" << std::endl;

    // Iterate over all .mwcnf files in the directory
    for (const auto& entry : fs::directory_iterator(target_dir)) {
        if (entry.path().extension() == ".mwcnf") {
            std::string filepath = entry.path().string();
            Instance inst = load_instance(filepath);
            
            if (inst.num_vars == 0) continue;

            for (int run = 0; run < runs_per_instance; ++run) {
                // Generate a true random seed for every run
                int seed = rd(); 
                
                MWSATSolver solver(inst, config, seed);
                RunResult res = solver.solve();

                // Print Result Row
                std::cout << inst.filename << ","
                          << run << ","
                          << seed << ","
                          << res.unsat << ","
                          << res.weight << ","
                          << std::fixed << std::setprecision(2) << res.time_ms << ","
                          << res.iterations << std::endl;
            }
        }
    }

    return 0;
}