#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "binary_buddy.h"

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

void* balloc(size_t size) {
    if (size == 0 || size > a.total_size) return NULL;
    
    // Calculate the target size (T), which must be a power of 2 >= max(size, M)
    size_t T = a.MINIMUM_ALLOC_SIZE;
    while (T < size) {
        if (T == 0) return NULL; // Overflow guard
        T *= 2;
    }
    
    if (T > a.total_size) {
        return NULL;
    }
    
    // Check if the root has enough contiguous free space
    if (a.tree[1] < T) {
        return NULL; // Not enough space
    } 
    
    // Traverse the tree to find the appropriate block
    size_t i = 1;
    size_t current_size = a.total_size;
    size_t offset = 0;
    
    while (current_size > T) {
        current_size /= 2;
        // Always favor the left child to satisfy the "lowest address" policy
        if (a.tree[2 * i] >= T) {
            i = 2 * i;
        } else {
            i = 2 * i + 1;
            offset += current_size;
        }
    }
    
    // Mark the node as allocated
    a.node_is_allocated[i] = 1;
    a.tree[i] = 0; // 0 free space remaining in this subtree
    a.used_space += current_size;
    
    // Update the max free space available in all ancestors
    size_t parent = i / 2;
    size_t node_size = current_size * 2;
    
    while (parent > 0) {
        size_t left = a.tree[2 * parent];
        size_t right = a.tree[2 * parent + 1];
        if (left == node_size / 2 && right == node_size / 2) {
            a.tree[parent] = node_size; // Both children completely free -> parent is completely free
        } else {
            a.tree[parent] = (left > right) ? left : right; // Max of the two children
        }
        parent /= 2;
        node_size *= 2;
    }
    
    return (void*)((char*)a.base + offset);
}

void bfree(void* ptr) {
    if (!ptr) return;
    
    // Validate pointer bounds
    if (ptr < a.base || (char*)ptr >= (char*)a.base + a.total_size) return;
    
    size_t offset = (char*)ptr - (char*)a.base;
    
    // The offset must be aligned with the minimum block size
    if (offset % a.MINIMUM_ALLOC_SIZE != 0) return;
    
    // Locate the corresponding leaf node in the tree
    size_t i = a.NUMBER_OF_LEAF_NODES + (offset / a.MINIMUM_ALLOC_SIZE);
    size_t node_size = a.MINIMUM_ALLOC_SIZE;
    
    // Climb up the tree to find exactly which node was allocated
    int found = 0;
    while (i > 0) {
        if (a.node_is_allocated[i]) {
            found = 1;
            break;
        }
        i /= 2;
        node_size *= 2;
    }
    
    // Prevent double-free or freeing an invalid pointer
    if (!found) return; 
    
    // Mark as free
    a.node_is_allocated[i] = 0;
    a.tree[i] = node_size; // The entire block is now free
    a.used_space -= node_size;
    
    // Update the ancestors (merging buddies logic is naturally handled here)
    size_t parent = i / 2;
    node_size *= 2;
    
    while (parent > 0) {
        size_t left = a.tree[2 * parent];
        size_t right = a.tree[2 * parent + 1];
        if (left == node_size / 2 && right == node_size / 2) {
            a.tree[parent] = node_size; // Buddies merged!
        } else {
            a.tree[parent] = (left > right) ? left : right;
        }
        parent /= 2;
        node_size *= 2;
    }
}

static int init_structures(const void* memory_base, size_t size){
    a.base = memory_base;
    a.total_size = size;
    a.used_space = 0;
    
    // Calculate minimum size from macro
    a.MINIMUM_ALLOC_SIZE = (size_t)1 << MIN_ALLOC_SIZE_BITS;

    if (size < a.MINIMUM_ALLOC_SIZE) {
        return -1; // Total size must be at least the minimum block size
    }
    
    a.NUMBER_OF_LEAF_NODES = size / a.MINIMUM_ALLOC_SIZE;
    
    // Allocate the binary tree structure
    // We use calloc/malloc for the metadata to avoid consuming the user mmap region
    a.tree = (size_t*)malloc(2 * a.NUMBER_OF_LEAF_NODES * sizeof(size_t));
    if (!a.tree) {
        return -1;
    }
    
    a.node_is_allocated = (uint8_t*)calloc(2 * a.NUMBER_OF_LEAF_NODES, sizeof(uint8_t));
    if (!a.node_is_allocated) {
        free(a.tree);
        return -1;
    }
    
    // Initialize the tree values bottom-up
    // Leaves
    for (size_t i = a.NUMBER_OF_LEAF_NODES; i < 2 * a.NUMBER_OF_LEAF_NODES; i++) {
        a.tree[i] = a.MINIMUM_ALLOC_SIZE;
    }

    // Internal nodes
    for (size_t i = a.NUMBER_OF_LEAF_NODES - 1; i > 0; i--) {
        a.tree[i] = a.tree[2 * i] + a.tree[2 * i + 1];
    }
    
    return 0;
}

static void free_structures() {
    if (a.tree) {
        free(a.tree);
        a.tree = NULL;
    }

    if (a.node_is_allocated) {
        free(a.node_is_allocated);
        a.node_is_allocated = NULL;
    }
}