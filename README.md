# Maximum Weighted Satisfiability Solver (MWSAT)

## Overview

This repository contains a `C++` implementation of a heuristic solver for the Maximum Weighted Satisfiability problem (MWSAT). The project was developed as part of a **Combinatorial Optimization** course to explore the creation and evaluation of adaptive heuristic algorithms using Simulated Annealing. It includes a detailed academic report covering the mathematical formulation, parameter tuning methodologies (White Box), and final experimental verification (Black Box).

The MWSAT problem combines the hard constraints of the Boolean Satisfiability Problem (SAT) with an optimization objective. Given a set of boolean variables with associated non-negative weights and a formula in CNF, the goal is to find a truth assignment that:
1. Satisfies the formula (makes it TRUE).
2. Maximizes the sum of weights of the variables assigned TRUE.

This solver is designed to be adaptive. It does not require manual parameter tuning for different instance sizes (ranging from 20 to 100 variables). It handles both standard and "deceptive" weight distributions by dynamically adjusting its initial temperature and utilizing a robust cooling schedule.

## Approach

The solution utilizes **Simulated Annealing (SA)**, a probabilistic technique chosen for its ability to escape local optima.

### Energy Function
To handle the dual nature of the problem (satisfiability + optimization), the solver uses a hybrid energy function:
`E(S) = (P * N_unsat) + (W_max - W_current)`

Here, `W_max` represents the total sum of weights of all variables, `W_current` is the sum of weights of variables currently assigned TRUE, and `P` is a heavy penalty factor (`W_max + 1`). This ensures that any solution satisfying all clauses is strictly "better" (has lower energy) than any unsatisfiable solution, regardless of the weights. The algorithm prioritizes finding a valid SAT assignment first, then optimizes for weight.

### Heuristic Strategy
Based on a "White Box" analysis phase involving extensive parameter tuning (Factorial Design), the final algorithm uses the following configuration:

- **Neighbor Generation (Focused Mode):** Instead of purely random flips, the algorithm uses domain knowledge. With a probability of 0.5, it specifically selects a variable from a currently *unsatisfied* clause to flip. This accelerates convergence toward a valid SAT state.
- **Cooling Schedule:** A slow cooling rate (`alpha = 0.99`) is paired with a high equilibrium coefficient (`100 * N_vars`) to enforce a "loitering" behavior. This ensures the system spends enough time exploring complex areas of the search space, preventing it from getting stuck in local optima too early.
- **Adaptive Initialization:** The initial temperature `T0` is not fixed but calculated dynamically by performing random walks to measure the average energy degradation of the specific instance.

## Results

The solver was evaluated on a dataset of instances ranging from 20 to 100 variables, including standard (`M`, `N`) and deceptive (`Q`, `R`) weight profiles.

- **Verified Instances (20-75 vars):** The algorithm achieved a near-perfect SAT rate (>99%) across all types. For standard instances, it found the global optimum in over 99% of runs. Deceptive instances proved harder but still maintained respectable optimality rates, staying above 96% for 50-variable instances and near 80% for 75-variable instances.
- **Large-Scale Instances (100 vars):** For these sizes, the true global optima are unknown, so performance was measured against the "Best Known Solution" (the maximum weight found across all experimental runs). While hitting this specific target became statistically harder as the search space expanded, the solver maintained a 97.7% SAT rate and demonstrated high stability in finding valid, high-quality assignments.
- **Performance:** The chosen configuration prioritizes deep exploration over rapid convergence. While this results in higher computational effort compared to aggressive cooling schedules, it significantly increases the probability of finding better solutions in complex landscapes where faster methods often fail.

## Repository Structure

- `mwsat_solver.cpp`: The source code for the Simulated Annealing solver.
- `analysis.ipynb`: A Jupyter Notebook with statistical analysis of the experimental results.
- `report.pdf`: The complete project report.

Due to the large size of the datasets and raw logs, the `data/` and `results/` directories are not included in this repository.