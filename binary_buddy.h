#ifndef BINARY_BUDDY_H
#define BINARY_BUDDY_H

#include <stddef.h>
#include "buddy_size.h"

// You can add code/struct here if needed
#define LEVELS (MAX_ALLOC_SIZE_BITS - MIN_ALLOC_SIZE_BITS)
#define MAX_DESCRIPTORS (MAX_ALLOC_SIZE / MIN_ALLOC_SIZE) // Maximum number of blocks that can be allocated

typedef struct Node
{
    size_t offset;     // Offset of the free block from the base address
    int order;      // Order of the block
    struct Node *next; // Pointer to the next Node in the free list
} Node;

typedef struct FreeList
{
    size_t block_size; // Size of the block
    Node *head;        // Pointer to the head of the free list for this block size
    Node *tail;        // Pointer to the next block in the free list
} FreeList;

// ------------------- START PROTECTED CODE -------------------

/*
 * Initialize the buddy allocator with a memory region of given size.
 * Returns a pointer to the base of the memory region on success, NULL on failure.
 */
void *init_buddy(size_t size);

/*
 * Release the memory region used by the buddy allocator.
 * Returns 0 on success, -1 on failure.
 */
int free_buddy();

/*
 * Allocate a memory chunk of given size.
 * Returns a pointer to the allocated chunk, NULL on failure.
 */
void *balloc(size_t size);

/*
 * Deallocate a previously allocated memory chunk.
 */
void bfree(void *ptr);

/*
 * Get the total used space in bytes in the allocator.
 */
size_t get_used_space();

typedef struct
{
    // The 3 fields below are protected
    const void *base;  // Base address of the memory region
    size_t used_space; // Total used space in the allocator
    size_t total_size; // Total size of the memory region

    // ------------------- END PROTECTED CODE -------------------

    // Add some fields here
    FreeList free_lists[LEVELS + 1]; // Array of free lists for each block size
    Node node_pool[MAX_DESCRIPTORS]; // Pool of nodes for the free lists
    Node *unused_nodes; // Pointer to the head of the list of unused nodes in the node pool
    Node *allocated_list; // Pointer to the head of the list of allocated blocks

} Allocator; // Cannot modify the name of this struct, but you can add fields to it

// You can add code/struct here if needed

#endif // BINARY_BUDDY_H
