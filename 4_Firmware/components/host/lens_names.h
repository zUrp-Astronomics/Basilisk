/* Lens names by LensType2 code, the value decoded from 0x07 offsets 9-10 (lens_id_product): HOST names a
 * lens with it when the lens has sent no 0x3F name. The table is lens_names.c. */
#ifndef LENS_NAMES_H
#define LENS_NAMES_H

#include <stddef.h>
#include <stdint.h>

/* The name of code, a static string; NULL if the code is unknown. Pure: callable from any task. */
const char *lens_name_lookup(uint16_t code);

#endif
