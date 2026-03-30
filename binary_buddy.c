#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "binary_buddy.h"

// Valeur pour indiquer qu'un nœud ne possède plus aucun espace libre
#define FULLY_ALLOCATED ((size_t)-1)

/*
* Initalize the structures needed for the buddy allocator.
* Returns 0 on success, -1 on failure.
*/
static int init_structures(const void* memory_base, size_t size);

/*
* Free the buddy allocator's internal data structures.
*/
static void free_structures();

// ------------------- START PROTECTED CODE -------------------

Allocator a;

void* init_buddy(size_t size){
    void* memory_base = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory_base == MAP_FAILED) {
        perror("mmap");
        return NULL;
    }
    
    if (init_structures(memory_base, size) != 0) { 
        munmap(memory_base, size);
        return NULL;
    }
    
    return memory_base;
}

int free_buddy() {
    free_structures();
    return munmap((void*)a.base, a.total_size);
}

size_t get_used_space(){
    return a.used_space;
}

// ------------------- END PROTECTED CODE -------------------

/**
 * Calcule la profondeur d'un nœud dans l'arbre en fonction de son index.
 * La racine (1) est à la profondeur 0. Ses enfants (2, 3) à la profondeur 1, etc.
 * @param i L'index du nœud dans l'arbre binaire.
 */
static inline int get_depth(size_t i) {
    int depth = 0;
    while (i > 1) {
        i /= 2;
        depth++;
    }
    return depth;
}

/**
 * Récupère l'espace libre disponible d'un nœud.
 * Utilise l'approche "Lazy" : si la case vaut 0, on calcule sa taille mathématiquement.
 * @param i L'index du nœud dans l'arbre binaire.
*/
static inline size_t get_capacity(size_t i) {
    size_t val = a.tree[i];
    
    // Si la valeur a été modifiée par notre programme
    if (val != 0) {
        return (val == FULLY_ALLOCATED) ? 0 : val;
    }
    
    // Si la valeur est 0, le nœud est "vierge" (totalement libre).
    // On calcule sa capacité maximale en fonction de sa profondeur.
    int depth = get_depth(i);
    return a.total_size / ((size_t)1 << depth);
}

void* balloc(size_t size) {
    if (size == 0 || size > a.total_size) return NULL;
    
    // Calculer la taille cible (T) qui est une puissance de 2
    size_t T = a.MINIMUM_ALLOC_SIZE;
    while (T < size) {
        if (T == 0) return NULL; // Sécurité anti-overflow
        T *= 2;
    }
    
    // Vérifier si la racine a assez de place
    if (get_capacity(1) < T) return NULL; 
    
    // Descente dans l'arbre
    size_t i = 1;
    size_t current_size = a.total_size;
    size_t offset = 0;
    
    while (current_size > T) {
        current_size /= 2;
        size_t left_child = 2 * i;
        
        // Si la branche de gauche est vierge, on plonge !
        if (get_capacity(left_child) == current_size) {
            i = left_child;
            while (current_size > T) {
                i *= 2;
                current_size /= 2;
            }
            break; 
        } 
        // Sinon recherche classique (Lowest Address Policy)
        else if (get_capacity(left_child) >= T) {
            i = left_child;
        } else {
            i = left_child + 1;
            offset += current_size;
        }
    }
    
    // Marquer le nœud
    a.node_is_allocated[i] = 1;
    a.tree[i] = FULLY_ALLOCATED; 
    a.used_space += current_size;
    
    // Remontée : Mettre à jour la capacité des ancêtres
    size_t parent = i / 2;
    size_t child_size = current_size; 
    size_t node_size = current_size * 2;
    
    while (parent > 0) {
        size_t left = get_capacity(2 * parent);
        size_t right = get_capacity(2 * parent + 1);
        size_t new_val;
        
        if (left == child_size && right == child_size) {
            new_val = node_size; // Fusion logique
        } else {
            new_val = (left > right) ? left : right; // Maximum des enfants
        }
        
        // Si la capacité du parent ne change pas, on arrête la remontée.
        if (get_capacity(parent) == new_val) break; 
        
        a.tree[parent] = (new_val == 0) ? FULLY_ALLOCATED : new_val;
        
        parent /= 2;
        child_size = node_size;
        node_size *= 2;
    }
    
    return (void*)((char*)a.base + offset);
}

void bfree(void* ptr) {
    if (!ptr) return;
    
    // Validation de l'adresse
    if (ptr < a.base || (char*)ptr >= (char*)a.base + a.total_size) return;
    size_t offset = (char*)ptr - (char*)a.base;
    
    // Vérification de l'alignement
    if (offset % a.MINIMUM_ALLOC_SIZE != 0) return;
    
    // Trouver la feuille de départ
    size_t i = a.NUMBER_OF_LEAF_NODES + (offset / a.MINIMUM_ALLOC_SIZE);
    size_t node_size = a.MINIMUM_ALLOC_SIZE;
    
    // Remonter pour trouver le bloc exact alloué par l'utilisateur
    int found = 0;
    while (i > 0) {
        if (a.node_is_allocated[i]) {
            found = 1;
            break;
        }
        i /= 2;
        node_size *= 2;
    }
    
    if (!found) return; // Anti double-free
    
    // Libérer le nœud en le remettant dans son état "vierge"
    a.node_is_allocated[i] = 0;
    a.tree[i] = 0; // 0 = capacité maximale théorique
    a.used_space -= node_size;
    
    // Remontée : Fusion (Merging)
    size_t parent = i / 2;
    size_t child_size = node_size;
    node_size *= 2;
    
    while (parent > 0) {
        size_t left = get_capacity(2 * parent);
        size_t right = get_capacity(2 * parent + 1);
        size_t new_val;

        if (left == child_size && right == child_size) {
            new_val = node_size; // Buddies fusionnés
        } else {
            new_val = (left > right) ? left : right;
        }
        
        // OPTIMISATION : Early Exit
        if (get_capacity(parent) == new_val) break;
        
        // Si le bloc redevient totalement libre, on le remet à 0 (vierge)
        if (new_val == node_size) {
            a.tree[parent] = 0; 
        } else {
            a.tree[parent] = new_val;
        }
        
        parent /= 2;
        child_size = node_size;
        node_size *= 2;
    }
}


static int init_structures(const void* memory_base, size_t size){
    // Initialisation des métadonnées de base
    a.base = memory_base;
    a.total_size = size;
    a.used_space = 0;
    
    // Calcul des constantes de taille
    // Utilisation d'un décalage de bits (1 << N) standard, portable et rapide
    a.MINIMUM_ALLOC_SIZE = (size_t)1 << MIN_ALLOC_SIZE_BITS;
    
    // Sécurité : L'espace total fourni par le mmap parent doit pouvoir contenir au moins un bloc
    if (size < a.MINIMUM_ALLOC_SIZE) {
        return -1; 
    }
    
    a.NUMBER_OF_LEAF_NODES = size / a.MINIMUM_ALLOC_SIZE;
    
    size_t tree_bytes = 2 * a.NUMBER_OF_LEAF_NODES * sizeof(size_t);
    a.tree = (size_t*)mmap(NULL, tree_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    
    if (a.tree == MAP_FAILED) {
        return -1; // Échec de l'allocation des métadonnées
    }
    
    size_t alloc_bytes = 2 * a.NUMBER_OF_LEAF_NODES * sizeof(uint8_t);
    a.node_is_allocated = (uint8_t*)mmap(NULL, alloc_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    
    if (a.node_is_allocated == MAP_FAILED) {
        // En cas d'erreur système, on évite les fuites mémoires avant de quitter
        munmap(a.tree, tree_bytes);
        a.tree = NULL;
        return -1;
    }
    
    return 0;
}

static void free_structures() {
    if (a.tree) {
        size_t tree_bytes = 2 * a.NUMBER_OF_LEAF_NODES * sizeof(size_t);
        munmap(a.tree, tree_bytes);
        a.tree = NULL;
    }
    
    if (a.node_is_allocated) {
        size_t alloc_bytes = 2 * a.NUMBER_OF_LEAF_NODES * sizeof(uint8_t);
        munmap(a.node_is_allocated, alloc_bytes);
        a.node_is_allocated = NULL;
    }
}