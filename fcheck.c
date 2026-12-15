#include <stdio.h>
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <assert.h>
#include <stdbool.h>

#include "types.h"
#include "fs.h"

#define BLOCK_SIZE (BSIZE)

#define BOLD "\033[1m"
#define RESET "\033[0m"

static bool 
valid_block(struct superblock *sb, uint b)
{
  return b >= (sb->size - sb->nblocks) && (b < sb->size); 
}

static bool 
bitmap_used(uchar *bitmap, uint b)
{
  return (bitmap[b/8] & (1 << (b%8))) != 0;
}

int
main(int argc, char *argv[])
{
  int i,n,fsfd;
  char *addr;
  struct dinode *dip;
  struct superblock *sb;
  struct dirent *de;

  int *block_uses = calloc(sb->size, sizeof(int)); 
  if(block_uses == NULL)
  {
    perror("calloc");
    exit(1);
  }
  int *inode_ref = calloc(sb->ninodes, sizeof(int)); 
  if(inode_ref == NULL)
  {
    perror("calloc");
    exit(1);
  }

  if(argc < 2){
    fprintf(stderr, "Usage: sample fs.img ...\n");
    exit(1);
  }


  fsfd = open(argv[1], O_RDONLY);
  if(fsfd < 0){
    perror(argv[1]);
    exit(1);
  }

  /* Dont hard code the size of file. Use fstat to get the size */
  struct stat st; 
  if(fstat(fsfd, &st) < 0)
  {
    perror("mmap failed");
	  exit(1);
  }
  addr = mmap(NULL, st.size, PROT_READ, MAP_PRIVATE, fsfd, 0);

  /* read the super block */
  sb = (struct superblock *) (addr + 1 * BLOCK_SIZE);
  printf("fs size %d, no. of blocks %d, no. of inodes %d \n", sb->size, sb->nblocks, sb->ninodes);

  /* read the inodes */
  dip = (struct dinode *) (addr + IBLOCK((uint)0)*BLOCK_SIZE); 
  printf("begin addr %p, begin inode %p , offset %td \n", addr, dip, (char *)dip -addr);
  uchar *bitmap = (uchar *)(addr + BBLOCK(0, sb->ninodes) * BLOCK_SIZE); 

  for(uint inum = 0; inum < sb->ninodes; inum++)
  {
    short type = dip[inum].type;
    
    if(type == 0)
    {
      continue; 
    }

    if(type != 1 && type != 2 && type != 3)
    {
      printf(BOLD "ERROR: bad inode." RESET "\n");
      exit(1);
    }

    for(int i = 0; i < NDIRECT; i++)
    {
       uint block = dip[inum].addrs[i]; 
       if(block != 0 && !valid_block(sb, block))
       {
         printf(BOLD "ERROR: bad direct address in inode." RESET "\n");
         exit(1);
       }
       if(!bitmap_used(bitmap, block))
       {
        printf(BOLD "ERROR: address used by inode but marked as free in bitmap." RESET "\n"); 
        exit(1); 
       }

      block_uses[block]++;
      if(block_uses[block] > 1)
      {
        printf(BOLD "ERROR: direct address used more than once." RESET "\n");
        exit(1); 
      }
    }

    uint indirectBlock = dip[inum].addrs[NDIRECT]; 
    if(indirectBlock != 0)
    {
      if(!valid_block(sb, indirectBlock))
      {
        printf(BOLD "ERROR: bad indirect address in inode." RESET "\n");
        exit(1);
      }
      if(!bitmap_used(bitmap, indirectBlock))
      {
        printf(BOLD "ERROR: address used by inode but marked as free in bitmap" RESET "\n"); 
        exit(1);
      }

      block_uses[indirectBlock]++; 
      if(block_uses[indirectBlock] > 1)
      {
        printf(BOLD "ERROR: indirect address used more than once." RESET "\n"); 
        exit(1); 
      }

      uint *entries = (uint *)(addr + indirectBlock * BLOCK_SIZE); 
      for(int i = 0; i < NINDIRECT; i++)
      {
        uint b = entries[i]; 
        if(b != 0 && !valid_block(sb, b))
        {
          printf(BOLD "ERROR: bad indirect address in inode." RESET "\n"); 
          exit(1); 
        }
        if(!bitmap_used(bitmap, b))
        {
          printf(BOLD "ERROR: address used by inode but marked as free in bitmap" RESET "\n"); 
          exit(1);
        }

        block_uses[b]++; 
        if(block_uses[b] > 1)
        {
          printf(BOLD "ERROR: indirect address used more than once." RESET "\n"); 
          exit(1); 
        }
      }
    }

  }


  // read root inode
  printf("Root inode  size %d links %d type %d \n", dip[ROOTINO].size, dip[ROOTINO].nlink, dip[ROOTINO].type);

  // get the address of root dir 
  de = (struct dirent *) (addr + (dip[ROOTINO].addrs[0])*BLOCK_SIZE);

  // print the entries in the first block of root dir 

  n = dip[ROOTINO].size/sizeof(struct dirent);
  for (i = 0; i < n; i++,de++){
 	printf(" inum %d, name %s ", de->inum, de->name);
  	printf("inode  size %d links %d type %d \n", dip[de->inum].size, dip[de->inum].nlink, dip[de->inum].type);
  }
  exit(0);

}

