/* The new and improved elfload! (Now with 50% extra coolness (and 90% less comments)) */

#include "os.h"
#include "types.h"
#include "malloc.h"
#include "string.h"
#include "stdio.h"
#include "elfload.h"
#include "elf.h"
#include "vfs/vfs.h" /* for MAX_PATH */

#include "aspace.h"

#ifndef PT_GNU_STACK
#define PT_GNU_STACK 0x6474e551	/* the stack's flags: nothing to load */
#endif

#define CHECK(cond) do { if(!(cond)) { return -1; }} while(0) /* Like assert() but less fatal */

/* Makes as the sections of the image (size bytes): each LOAD segment's file
   data (copied), and its zeroed rest */
static int process_elf(const unsigned char *image, unsigned int size, void **entry, aspace_t *as)
{
	CHECK(image != NULL);
	CHECK(entry != NULL);
	CHECK(as != NULL);
	CHECK(size >= sizeof(Elf32_Ehdr));

	const Elf32_Ehdr *ehdr = (const Elf32_Ehdr *)image;
	unsigned int i;
	unsigned char *address;
	
	CHECK((ehdr->e_ident[EI_MAG0] == ELFMAG0) &&
	      (ehdr->e_ident[EI_MAG1] == ELFMAG1) &&
	      (ehdr->e_ident[EI_MAG2] == ELFMAG2) &&
	      (ehdr->e_ident[EI_MAG3] == ELFMAG3));
	
	CHECK((ehdr->e_ident[EI_CLASS] == ELFCLASS32)	&& /* Bits */
	      (ehdr->e_ident[EI_DATA] == ELFDATA2LSB)	&& /* Endianess */
	      (ehdr->e_ident[EI_VERSION] == EV_CURRENT)	&& /* Version */
	      (ehdr->e_machine == EM_386)		&& /* Architecture TODO: other archs? */
	      (ehdr->e_type == ET_EXEC)			&& /* Type */
	      (ehdr->e_version == EV_CURRENT));		   /* Version (again...) */

	/* The program headers must be in the image (svn trusted them) */
	CHECK(ehdr->e_phentsize == sizeof(Elf32_Phdr));
	CHECK(ehdr->e_phoff <= size && ehdr->e_phnum <= (size - ehdr->e_phoff) / sizeof(Elf32_Phdr));
	const Elf32_Phdr *phdr = (const Elf32_Phdr *)(image + ehdr->e_phoff);
	
	*entry = (void *)ehdr->e_entry;
	
	for(i = 0; i < ehdr->e_phnum; i++) {
		switch(phdr[i].p_type) {
		case PT_NULL:
		case PT_GNU_STACK:
		case PT_NOTE:
		case PT_PHDR:
			break;
		case PT_LOAD:
			if(phdr[i].p_memsz < phdr[i].p_filesz) {
				printf("Warning: strange LOAD phdr %u (p_memsz < p_filesz) Ignoring.\n", i);
				break;
			}
			/* (its data must be in the image) */
			CHECK(phdr[i].p_offset <= size && phdr[i].p_filesz <= size - phdr[i].p_offset);
			if(phdr[i].p_filesz != 0) {
				CHECK(address = (unsigned char *)malloc(phdr[i].p_filesz));
				memcpy(address, image + phdr[i].p_offset, phdr[i].p_filesz);
				if(add_sect(as, (unsigned char *)phdr[i].p_vaddr, address, phdr[i].p_filesz) != 0) {
					free(address);
					return -1;
				}
			}
			if(phdr[i].p_memsz > phdr[i].p_filesz) { /* This contains the BSS */
				CHECK(add_sect(as, (unsigned char *)(phdr[i].p_vaddr + phdr[i].p_filesz), NULL,
					phdr[i].p_memsz - phdr[i].p_filesz) == 0);
			}
			break;
		case PT_INTERP:
		case PT_DYNAMIC:
			printf("No support for dynamic sections\n");
			return -1;
		default:
			printf("Warning: unknown phdr type %u in phdr %u\n", (unsigned)phdr[i].p_type, i);
			break;
		}
	}
	dump_aspace(as);
	return 0;
}

/* Reads the file name's length bytes from sender, then the whole file:
   null (with the answer sent) if that fails */
static unsigned char *load_from_vfs(pid_t sender, unsigned int length, unsigned int *file_size)
{
	if(length == 0 || length > MAX_PATH) {
		post_ipc(sender, CODE_ELF_BAD, NULL, 0, NULL, 0);
		return NULL;
	}
	char *fname = (char *)malloc(length + 1);
	if(!fname) {
		post_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
		return NULL;
	}
	struct ipc_mesg ack = { .to = sender, .message = CODE_ELF_ACK };
	struct ipc_mesg name = { .copy_data = fname, .copy_length = length };
	send_ipc(&ack, &name);
	fname[length] = '\0';
	
	/* Open up & grab the size (stdio reads it in pieces, as large as the
	   VFS answers) */
	FILE *file = fopen(fname, "rb");
	free(fname);
	if(!file) {
		post_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
		return NULL;
	}
	fseek(file, 0, SEEK_END);
	long fsize = ftell(file);
	rewind(file);
	if(fsize <= 0 || (unsigned long)fsize > MAX_EXE_SIZE) {
		/* empty, unreadable or too big */
		fclose(file);
		post_ipc(sender, CODE_ELF_BAD, NULL, 0, NULL, 0);
		return NULL;
	}
	
	/* Read in! */
	unsigned char *image = (unsigned char *)virt_alloc((size_t)fsize);
	if(!image) {
		fclose(file);
		post_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
		return NULL;
	}
	size_t got = fread(image, 1, (size_t)fsize, file);
	fclose(file);
	if(got != (size_t)fsize) {
		virt_free(image, (size_t)fsize);
		post_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
		return NULL;
	}
	*file_size = (unsigned int)fsize;
	return image;
}

void entry(void)
{
	unsigned int buffer;	/* IPC: the image's size, VFS: the file name's length */
	pid_t new_process;
	
	aspace_t *as;
	void *entry_point;
	unsigned char *image;
	unsigned int file_size;
	
	set_ipc_name("ELFloader");
	
	while(1) {
		/* Step 1: load the ELF image through IPC or disk */
		struct ipc_mesg ipc_in = { .to = INVALID_PID, .copy_data = &buffer, .copy_length = sizeof(unsigned int) };
		receive_ipc(&ipc_in);
		pid_t sender = ipc_in.to;
		switch(ipc_in.message) {
		case CODE_ELF_LOAD_IPC:
			if(buffer > MAX_EXE_SIZE || buffer == 0) {
				post_ipc(sender, CODE_ELF_BAD, NULL, 0, NULL, 0);
				continue;
			}
			file_size = buffer;
			
			if(!(image = (unsigned char *)virt_alloc(file_size))) {
				post_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
				continue;
			}
			
			/* receive the image (no more than it said) */
			struct ipc_mesg ack = { .to = sender, .message = CODE_ELF_ACK };
			struct ipc_mesg file = { .copy_data = image, .copy_length = file_size };
			send_ipc(&ack, &file);
			break;
		case CODE_ELF_LOAD_VFS:
			if(!(image = load_from_vfs(sender, buffer, &file_size)))
				continue;
			break;
		default:
			printf("ELF: Got bad ipc code %i from 0x%X\n", (int)ipc_in.message, (unsigned)sender);
			post_ipc(sender, CODE_ELF_BAD, NULL, 0, NULL, 0);
			continue;
		}
		
		/* Step 3: Load it */
		as = new_aspace();
		if(!as || process_elf(image, file_size, &entry_point, as)) {
			post_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
			free_aspace(as);
			virt_free(image, file_size);
			continue;
		}
		virt_free(image, file_size);
		
		/* Step 4: Create the process & free the address space */
		new_process = create_process(as->sect, (pointer)entry_point, 0);
		if(new_process != INVALID_PID) {
			printf("created process 0x%X, size %x\n", (unsigned)new_process, as->size);
			post_ipc(sender, CODE_ELF_OK, &new_process, sizeof(pid_t), NULL, 0);
		} else {
			post_ipc(sender, CODE_ELF_FAIL, NULL, 0, NULL, 0);
		}
		free_aspace(as);
	}
}
