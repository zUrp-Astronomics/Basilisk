/* The adapter of the fake 135 to the common "fake lens" interface (sim/lens_sim.h), implemented by
 * sim/lens_sim_135.c. */
#ifndef LENS_SIM_135_H
#define LENS_SIM_135_H

#include "lens135.h"
#include "lens_sim.h"

/* The fake 135 `l`, initialised by the caller (l135_init), seen through the common interface. */
lens_sim_t lens_sim_135(l135_t *l);

#endif
