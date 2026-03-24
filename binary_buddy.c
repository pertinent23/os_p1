#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <math.h>
#include <sys/mman.h>
#include "binary_buddy.h"

/*
 * Initalize the structures needed for the buddy allocator.
 * Returns 0 on success, -1 on failure.
 */
static int init_structures(const void *memory_base, size_t size);

/*
 * Free the buddy allocator's internal data structures.
 */
static void free_structures();

/*
 * Find a free block of memory of the given size.
 * Returns a pointer to the block if found, NULL otherwise.
 */
static Node *find_free_block(size_t block_size);

/*
 * Split a block of memory into two smaller blocks.
 */
static Node *split_block(Node *node, size_t current_size);

/*
 * Mark a block of memory as allocated.
 */
static void mark_block_allocated(Node *node, size_t block_size);

/*
 * Get the order of the block size that can accommodate the requested size.
 * Returns the order on success, -1 on failure.
 */
static int request_order(size_t size);

/*
 * Get the next power of 2 greater than or equal to the given size.
 */
static int next_power_of_2(size_t size);

/* ------------------- START PROTECTED CODE ------------------- */

Allocator a;

void *init_buddy(size_t size)
{
    void *memory_base = mmap(NULL, size, PROT_READ | PROT_WRITE,
                             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory_base == MAP_FAILED)
    {
        perror("mmap");
        return NULL;
    }

    if (init_structures(memory_base, size) != 0)
    {
        munmap(memory_base, size);
        return NULL;
    }

    return memory_base;
}

int free_buddy()
{
    free_structures();
    return munmap((void *)a.base, a.total_size);
}

size_t get_used_space()
{
    return a.used_space;
}

/* ------------------- END PROTECTED CODE ------------------- */

void *balloc(size_t size)
{
    if (size == 0 || size > a.total_size)
    {
        return NULL;
    }

    size_t alloc_size = next_power_of_2(size);
    if (alloc_size < MIN_ALLOC_SIZE)
    {
        alloc_size = MIN_ALLOC_SIZE;
    }

    int target_order = request_order(alloc_size);
    if (target_order == -1)
    {
        return NULL;
    }

    Node *block = find_free_block(alloc_size);
    if (block == NULL)
    {
        return NULL;
    }

    while (block->order > target_order)
    {
        block = split_block(block, a.free_lists[block->order].block_size);
        if (block == NULL)
        {
            return NULL;
        }
    }

    mark_block_allocated(block, alloc_size);

    return (void *)((char *)a.base + block->offset);
}

void bfree(void *ptr)
{
}

static int init_structures(const void *memory_base, size_t size)
{
    assert(memory_base != NULL && size > 0);

    a.base = memory_base;
    a.total_size = size;
    a.used_space = 0;
    a.allocated_list = NULL;

    /* initialise the free lists */
    for (int i = 0; i <= LEVELS; i++)
    {
        a.free_lists[i].block_size = (size_t)(MIN_ALLOC_SIZE << i);
        a.free_lists[i].head = NULL;
        a.free_lists[i].tail = NULL;
    }

    /* Initialise the node pool */
    for (int i = 0; i < MAX_DESCRIPTORS - 1; i++)
    {
        a.node_pool[i].next = &a.node_pool[i + 1];
    }
    a.node_pool[MAX_DESCRIPTORS - 1].next = NULL;
    a.unused_nodes = &a.node_pool[0];

    /* Create the initial free block */
    Node *initial = a.unused_nodes;
    if (initial == NULL)
    {
        return -1;
    }

    a.unused_nodes = a.unused_nodes->next;

    int initial_order = request_order(size);
    if (initial_order == -1)
    {
        return -1;
    }

    initial->offset = 0;
    initial->order = initial_order;
    initial->next = NULL;

    a.free_lists[initial_order].head = initial;
    a.free_lists[initial_order].tail = initial;

    return 0;
}

static void free_structures()
{
    for (int i = 0; i <= LEVELS; i++)
    {
        a.free_lists[i].head = NULL;
        a.free_lists[i].tail = NULL;
    }

    a.unused_nodes = NULL;
    a.allocated_list = NULL;
}

static void insert_free_block_sorted(int order, Node *node)
{
    if (node == NULL)
    {
        return;
    }

    node->next = NULL;

    /* Empty list */
    if (a.free_lists[order].head == NULL)
    {
        a.free_lists[order].head = node;
        a.free_lists[order].tail = node;
        return;
    }

    /* Insert before current head */
    if (node->offset < a.free_lists[order].head->offset)
    {
        node->next = a.free_lists[order].head;
        a.free_lists[order].head = node;
        return;
    }

    Node *prev = a.free_lists[order].head;
    Node *curr = a.free_lists[order].head->next;

    while (curr != NULL && curr->offset < node->offset)
    {
        prev = curr;
        curr = curr->next;
    }

    prev->next = node;
    node->next = curr;

    /* Inserted at the end */
    if (curr == NULL)
    {
        a.free_lists[order].tail = node;
    }
}

static Node *find_free_block(size_t block_size)
{
    int order = request_order(block_size); // Get the order for the requested block size
    if (order == -1)
    {
        return NULL;
    }

    for (int i = order; i <= LEVELS; i++)
    {
        if (a.free_lists[i].head != NULL)
        {
            Node *block = a.free_lists[i].head; // Get the first block from the free list
            a.free_lists[i].head = block->next; // Remove the block from the free list

            if (a.free_lists[i].head == NULL)
            {
                a.free_lists[i].tail = NULL; // If the free list is now empty, set the tail to NULL
            }

            block->next = NULL; // Detach the block from the free list
            return block;       // Return the found block
        }
    }

    return NULL;
}

static Node *split_block(Node *node, size_t current_size)
{
    if (node == NULL)
    {
        return NULL;
    }

    size_t new_size = current_size / 2;
    if (new_size < MIN_ALLOC_SIZE)
    {
        return NULL;
    }

    Node *new_node = a.unused_nodes;
    if (new_node == NULL)
    {
        return NULL;
    }

    a.unused_nodes = a.unused_nodes->next;

    /* Right buddy */
    new_node->offset = node->offset + new_size;
    new_node->order = node->order - 1;
    new_node->next = NULL;

    /* Left block */
    node->order = node->order - 1;
    node->next = NULL;

    int new_order = node->order;

    insert_free_block_sorted(new_order, new_node);

    return node;
}

static void mark_block_allocated(Node *node, size_t block_size)
{
    if (node == NULL)
    {
        return;
    }

    a.used_space += block_size;

    node->next = a.allocated_list;
    a.allocated_list = node;
}

static int next_power_of_2(size_t size)
{
    if (size == 0)
    {
        return 1;
    }

    size_t power = (size_t)ceil(log2((double)size));
    return (int)pow(2.0, (double)power);
}

static int request_order(size_t size)
{
    if (size == 0 || size > a.total_size)
    {
        return -1;
    }

    for (int order = 0; order <= LEVELS; order++)
    {
        if ((1UL << (MIN_ALLOC_SIZE_BITS + order)) >= size)
        {
            return order;
        }
    }

    return -1;
}