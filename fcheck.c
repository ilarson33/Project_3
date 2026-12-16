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

#define T_DIR 1
#define T_FILE 2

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

static uint 
file_block(char *addr, struct dinode *ip, uint n)
{
  if(n < NDIRECT)
  { 
    return ip->addrs[n];
  }
  if(ip->addrs[NDIRECT] == 0)
  {
    return 0; 
  }
  return ((uint *)(addr + ip->addrs[NDIRECT] * BLOCK_SIZE))[n-NDIRECT];
}

static uint
dir_lookup(char *addr, struct dinode *dir, const char *name)
{
  for(uint n = 0; (n < MAXFILE) && (n * BLOCK_SIZE < dir->size); n++)
  {
    uint b = file_block(addr, dir, n); 
    if(b == 0)
    {
      continue; 
    }
    struct dirent *de = (struct dirent *)(addr + b * BLOCK_SIZE); 
    for(int j = 0; j < BLOCK_SIZE / sizeof(struct dirent); j++)
    {
      if((de[j].inum != 0) && (strncmp(de[j].name, name, DIRSIZ) == 0))
      {
        return de[j].inum; 
      }
    }
  }
  return 0; 
}

// true if dir has an entry for inum, other than . and ..
static bool
dir_contains(char *addr, struct dinode *dir, uint inum)
{
  for(uint n = 0; (n < MAXFILE) && (n * BLOCK_SIZE < dir->size); n++)
  {
    uint b = file_block(addr, dir, n);
    if(b == 0)
    {
      continue;
    }
    struct dirent *de = (struct dirent *)(addr + b * BLOCK_SIZE);
    for(int j = 0; j < BLOCK_SIZE / sizeof(struct dirent); j++)
    {
      if(de[j].inum == inum &&
         strncmp(de[j].name, ".", DIRSIZ) != 0 &&
         strncmp(de[j].name, "..", DIRSIZ) != 0)
      {
        return true;
      }
    }
  }
  return false;
}

int
main(int argc, char *argv[])
{
  int fsfd;
  char *addr;
  struct dinode *dip;
  struct superblock *sb;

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
    perror("fstat failed");
	  exit(1);
  }
  addr = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fsfd, 0);
  if(addr == MAP_FAILED)
  {
    perror("mmap failed");
    exit(1);
  }

  /* read the super block */
  sb = (struct superblock *) (addr + 1 * BLOCK_SIZE);

  /* read the inodes */
  dip = (struct dinode *) (addr + IBLOCK((uint)0)*BLOCK_SIZE); 
  uchar *bitmap = (uchar *)(addr + BBLOCK(0, sb->ninodes) * BLOCK_SIZE); 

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

  for(uint inum = 0; inum < sb->ninodes; inum++)
  {
    short type = dip[inum].type;
    
    if(type == 0)
    {
      continue; 
    }

    if(type != 1 && type != 2 && type != 3)
    {
      fprintf(stderr, BOLD "ERROR: bad inode." RESET "\n"); // Check 1
      exit(1);
    }

    for(int i = 0; i < NDIRECT; i++)
    {
       uint block = dip[inum].addrs[i]; 
       if(block == 0)
       {
         continue; // slot not used
       }
       if(block != 0 && !valid_block(sb, block))
       {
         fprintf(stderr, BOLD "ERROR: bad direct address in inode." RESET "\n"); // Check 2
         exit(1);
       }
       if(!bitmap_used(bitmap, block))
       {
        // Bitmap check 5
        fprintf(stderr, BOLD "ERROR: address used by inode but marked free in bitmap." RESET "\n"); 
        exit(1); 
       }

      block_uses[block]++;
      if(block_uses[block] > 1)
      {
        // Check 7 
        fprintf(stderr, BOLD "ERROR: direct address used more than once." RESET "\n");
        exit(1); 
      }
    }

    uint indirectBlock = dip[inum].addrs[NDIRECT]; 
    if(indirectBlock != 0)
    {
      if(!valid_block(sb, indirectBlock))
      {
        // Check 2 indirect
        fprintf(stderr, BOLD "ERROR: bad indirect address in inode." RESET "\n");
        exit(1);
      }
      if(!bitmap_used(bitmap, indirectBlock))
      {
        // Bitmap check 5 for indirect blocks
        fprintf(stderr, BOLD "ERROR: address used by inode but marked free in bitmap." RESET "\n"); 
        exit(1);
      }

      block_uses[indirectBlock]++; 
      if(block_uses[indirectBlock] > 1)
      {
        // Check 8 for indirect blocks
        fprintf(stderr, BOLD "ERROR: indirect address used more than once." RESET "\n"); 
        exit(1); 
      }

      uint *entries = (uint *)(addr + indirectBlock * BLOCK_SIZE); 
      for(int i = 0; i < NINDIRECT; i++)
      {
        uint b = entries[i]; 
        if(b == 0)
        {
          continue; // slot not used
        }
        if(b != 0 && !valid_block(sb, b))
        {
          // Check 2 for direct blocks of indirect block
          fprintf(stderr, BOLD "ERROR: bad indirect address in inode." RESET "\n"); 
          exit(1); 
        }
        if(!bitmap_used(bitmap, b))
        {
          //check 5 for direct blocks of indirect block
          fprintf(stderr, BOLD "ERROR: address used by inode but marked free in bitmap." RESET "\n"); 
          exit(1);
        }

        block_uses[b]++; 
        if(block_uses[b] > 1)
        {
          //Check 8 
          fprintf(stderr, BOLD "ERROR: indirect address used more than once." RESET "\n"); 
          exit(1); 
        }
      }
    }

  }

  // check 3 
  if((dip[ROOTINO].type != T_DIR) || 
  (dir_lookup(addr, &dip[ROOTINO], "..") != ROOTINO))
  {
    fprintf(stderr, BOLD "ERROR: root directory does not exist." RESET "\n"); 
    exit(1);
  }

  // Check 4
  for(uint inum = 0; inum < sb->ninodes; inum++)
  {
    if(dip[inum].type != T_DIR)
    {
      continue; // only directories have . and ..
    }

    uint self = dir_lookup(addr, &dip[inum], ".");
    uint parent = dir_lookup(addr, &dip[inum], "..");

    if(self != inum || parent == 0)
    {
      fprintf(stderr, BOLD "ERROR: directory not properly formatted." RESET "\n");
      exit(1);
    }
  }

  // Check 10, and count references for checks 9, 11 and 12
  for(uint inum = 0; inum < sb->ninodes; inum++)
  {
    if(dip[inum].type != T_DIR)
    {
      continue;
    }

    for(uint n = 0; (n < MAXFILE) && (n * BLOCK_SIZE < dip[inum].size); n++)
    {
      uint b = file_block(addr, &dip[inum], n);
      if(b == 0)
      {
        continue;
      }

      struct dirent *entry = (struct dirent *)(addr + b * BLOCK_SIZE);
      for(int j = 0; j < BLOCK_SIZE / sizeof(struct dirent); j++)
      {
        uint ref = entry[j].inum;
        if(ref == 0)
        {
          continue; // empty entry
        }

        if(ref >= sb->ninodes || dip[ref].type == 0)
        {
          fprintf(stderr, BOLD "ERROR: inode referred to in directory but marked free." RESET "\n");
          exit(1);
        }

        // don't count . and ..
        if(strncmp(entry[j].name, ".", DIRSIZ) != 0 &&
           strncmp(entry[j].name, "..", DIRSIZ) != 0)
        {
          inode_ref[ref]++;
        }
      }
    }
  }

  // Check 6
  for(uint b = sb->size - sb->nblocks; b < sb->size; b++)
  {
    if(bitmap_used(bitmap, b) && block_uses[b] == 0)
    {
      fprintf(stderr, BOLD "ERROR: bitmap marks block in use but it is not in use." RESET "\n");
      exit(1);
    }
  }

  // Checks 9, 11 and 12
  for(uint inum = 0; inum < sb->ninodes; inum++)
  {
    short type = dip[inum].type;
    int refs = inode_ref[inum];

    if(type == 0)
    {
      continue;
    }

    // Check 9, the root is exempt because no other directory lists it
    if(refs == 0 && inum != ROOTINO)
    {
      fprintf(stderr, BOLD "ERROR: inode marked use but not found in a directory." RESET "\n");
      exit(1);
    }

    // Check 11
    if(type == T_FILE && refs != dip[inum].nlink)
    {
      fprintf(stderr, BOLD "ERROR: bad reference count for file." RESET "\n");
      exit(1);
    }

    // Check 12, the root should not be listed at all
    if(type == T_DIR && (refs > 1 || (inum == ROOTINO && refs > 0)))
    {
      fprintf(stderr, BOLD "ERROR: directory appears more than once in file system." RESET "\n");
      exit(1);
    }
  }

  // Check 4, .. must name the directory that lists this one
  for(uint inum = 0; inum < sb->ninodes; inum++)
  {
    if(dip[inum].type != T_DIR || inum == ROOTINO)
    {
      continue; // check 3 already covers the root
    }

    uint parent = dir_lookup(addr, &dip[inum], "..");
    if(dip[parent].type != T_DIR || !dir_contains(addr, &dip[parent], inum))
    {
      fprintf(stderr, BOLD "ERROR: directory not properly formatted." RESET "\n");
      exit(1);
    }
  }

  exit(0);

}

