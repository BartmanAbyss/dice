#ifndef _2111_H
#define _2111_H

#include "../chip_desc.h"

struct Ram2111Desc
{
	uint8_t data[256]; // 4 bits each
	int last_write;    // address
};

extern CHIP_DESC( 2111 );

#endif
