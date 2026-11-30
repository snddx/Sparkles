#pragma once
#include <stdint.h>

struct execve_module_entry {
    char name[256];
    void* fn;
};

int sys_execve(const char* path, const char** argv);
int sys_module_reg(struct execve_module_entry* entry);
int sys_execve_module(const char* path, const char** argv);