#include "cstdlib.h"
#include "dev.h"
#include "fs/vfs.h"
#include <stddef.h>

extern void *
phys_to_virt(uint64_t phys_addr);

static ssize_t
mem_read(vfs_node_t *node, uint32_t offset, uint32_t size, uint8_t *buffer)
{
	if (buffer == NULL)
		return -1;

	uint64_t phys = (uint64_t)offset;
	void *virt_src = phys_to_virt(phys);

	memcpy(buffer, virt_src, size);
	return size;
}

static vfs_operations_t mem_ops = {
    .read = mem_read};

void
dev_mem_init()
{
	vfs_node_t *node = vfs_alloc_node();
	if (node == NULL)
		return;
	node->type = VFS_CHAR_DEVICE;
	node->ops = &mem_ops;
	node->size = 2048;
	node->mask = 0600;

	devfs_register_device("mem", node);
}
