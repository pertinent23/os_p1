/*
 * Benchmark avancé pour binary_buddy.c
 * Compilation : gcc binary_buddy.c benchmark.c -O3 -march=native -Wall -o benchmark -lm
 * Exécution   : ./benchmark
 */

#define _POSIX_C_SOURCE 199309L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <assert.h>
#include "binary_buddy.h"

// Configuration du benchmark
#define NUM_RUNS 1000         // Nombre d'exécutions pour les statistiques
#define MAX_BLOCKS 6000      // Nombre maximum de pointeurs simultanés (ajusté pour 4GB max / 1MB min)
#define ACTIONS_COUNT 15000  // Nombre total d'actions par run (Alloc ou Free)

// Types d'opérations pour notre charge de travail pré-calculée
typedef enum {
    OP_ALLOC,
    OP_FREE
} OpType;

typedef struct {
    OpType type;
    size_t size;    // Utilisé si OP_ALLOC
    int ptr_index;  // Index du tableau de pointeurs à utiliser/libérer
} Action;

Action workload[ACTIONS_COUNT];
void* ptrs[MAX_BLOCKS];

// -----------------------------------------------------------------------------
// Utilitaire de mesure du temps en secondes (précision nanoseconde)
// -----------------------------------------------------------------------------
static double get_time_sec() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

// -----------------------------------------------------------------------------
// Pré-génération de la charge de travail pour ne pas biaiser le chronomètre
// -----------------------------------------------------------------------------
void generate_workload(size_t min_alloc, size_t max_alloc) {
    srand(42); // Graine fixe = reproductibilité parfaite entre les différentes versions de ton code
    
    int active_ptrs[MAX_BLOCKS];
    memset(active_ptrs, 0, sizeof(active_ptrs));
    int current_allocs = 0;

    for (int i = 0; i < ACTIONS_COUNT; i++) {
        // Décider si on alloue ou on libère (60% alloc, 40% free pour remplir progressivement)
        int do_alloc = (rand() % 100 < 60);

        if (do_alloc && current_allocs < MAX_BLOCKS) {
            // Trouver un slot libre
            int idx;
            do {
                idx = rand() % MAX_BLOCKS;
            } while (active_ptrs[idx]);

            // Générer une taille aléatoire (orientée vers des petites puissances pour fragmenter)
            size_t size;
            if (rand() % 2 == 0) {
                size = min_alloc + rand() % (min_alloc * 4); // Petits blocs
            } else {
                size = min_alloc + rand() % (max_alloc / 64); // Blocs moyens
            }

            workload[i].type = OP_ALLOC;
            workload[i].size = size;
            workload[i].ptr_index = idx;
            
            active_ptrs[idx] = 1;
            current_allocs++;
        } else if (current_allocs > 0) {
            // Libérer un bloc aléatoire existant
            int idx;
            do {
                idx = rand() % MAX_BLOCKS;
            } while (!active_ptrs[idx]);

            workload[i].type = OP_FREE;
            workload[i].ptr_index = idx;
            
            active_ptrs[idx] = 0;
            current_allocs--;
        } else {
            // Fallback si on veut libérer mais que tout est vide
            workload[i].type = OP_ALLOC;
            workload[i].size = min_alloc;
            workload[i].ptr_index = 0;
            active_ptrs[0] = 1;
            current_allocs++;
        }
    }
}

// -----------------------------------------------------------------------------
// Exécution pure de la charge de travail
// -----------------------------------------------------------------------------
void execute_workload() {
    for (int i = 0; i < ACTIONS_COUNT; i++) {
        Action cmd = workload[i];
        if (cmd.type == OP_ALLOC) {
            ptrs[cmd.ptr_index] = balloc(cmd.size);
            // On ne vérifie pas NULL ici intentionnellement pour aller le plus vite possible.
            // Une vraie charge de travail système gère les échecs d'allocation silencieusement ou via l'OS.
        } else {
            if (ptrs[cmd.ptr_index] != NULL) {
                bfree(ptrs[cmd.ptr_index]);
                ptrs[cmd.ptr_index] = NULL;
            }
        }
    }

    // Cleanup de fin de run pour remettre l'arbre à l'état initial
    for (int i = 0; i < MAX_BLOCKS; i++) {
        if (ptrs[i] != NULL) {
            bfree(ptrs[i]);
            ptrs[i] = NULL;
        }
    }
}

// -----------------------------------------------------------------------------
// MAIN
// -----------------------------------------------------------------------------
int main() {
    printf("==================================================\n");
    printf("  BENCHMARK: ALLOCATEUR BINARY BUDDY\n");
    printf("==================================================\n");
    
    size_t min_alloc = (size_t)1 << MIN_ALLOC_SIZE_BITS;
    size_t max_alloc = (size_t)1 << MAX_ALLOC_SIZE_BITS;

    printf("Configuration:\n");
    printf(" - Min Alloc Size : %lu bytes\n", min_alloc);
    printf(" - Max Alloc Size : %lu bytes\n", max_alloc);
    printf(" - Operations/Run : %d\n", ACTIONS_COUNT);
    printf(" - Nombre de Runs : %d\n\n", NUM_RUNS);

    // Initialisation
    void* base = init_buddy(max_alloc);
    if (!base) {
        fprintf(stderr, "Erreur fatale: init_buddy a échoué.\n");
        return 1;
    }

    // Préparation de la séquence d'instructions
    printf("-> Génération du workload deterministe... ");
    generate_workload(min_alloc, max_alloc);
    printf("Terminé.\n");

    // Phase d'échauffement (Warmup)
    // Résout les Page Faults initiaux et remplit les caches L1/L2
    printf("-> Phase d'échauffement (Warmup)... ");
    execute_workload();
    assert(get_used_space() == 0); // Sécurité : l'allocateur doit être propre
    printf("Terminé.\n\n");

    // Lancement du Benchmark
    printf("-> Lancement du benchmark...\n");
    double times[NUM_RUNS];
    double total_time = 0.0;

    for (int i = 0; i < NUM_RUNS; i++) {
        double start = get_time_sec();
        
        execute_workload();
        
        double end = get_time_sec();
        times[i] = end - start;
        total_time += times[i];
    }

    // Statistiques mathématiques
    double mean = total_time / NUM_RUNS;
    double variance_sum = 0.0;
    
    for (int i = 0; i < NUM_RUNS; i++) {
        variance_sum += (times[i] - mean) * (times[i] - mean);
    }
    double std_dev = sqrt(variance_sum / NUM_RUNS);

    // Résultats
    printf("==================================================\n");
    printf("  RESULTATS FINAUX\n");
    printf("==================================================\n");
    printf("Temps Total (pour %d runs) : %f secondes\n", NUM_RUNS, total_time);
    printf("Temps Moyen par run        : %f secondes\n", mean);
    printf("Déviation Standard (σ)     : %f secondes\n", std_dev);
    
    // Débit pur (Throughput)
    double ops_per_sec = ACTIONS_COUNT / mean;
    printf("Débit d'opérations         : %.0f ops/sec\n", ops_per_sec);
    printf("==================================================\n");

    free_buddy();
    return 0;
}