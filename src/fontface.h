/*
 * Copyright (c) 2026 Logic Magicians Software
 *
 * lmsb is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with lmsb.  If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * The choice of the bold face of the X front end.  A cell with the bold bit
 * is drawn with a bold face of the family in use, loaded beside the regular
 * one.  fontconfig always answers a request for a bold face, with whatever
 * it has, so the answer must be tested: it is a bold face of the same family
 * only when the family is the one asked for and the weight is at least
 * demibold.  Otherwise the front end draws the glyph twice, one pixel apart,
 * which makes any face look bold.  The function takes plain values so that it
 * can be tested without a display.
 */

#ifndef FONTFACE_H
#define FONTFACE_H

/* The weights of fontconfig (FC_WEIGHT_DEMIBOLD and FC_WEIGHT_BOLD). */
#define FONTFACE_DEMIBOLD 180
#define FONTFACE_BOLD 200


/* Nonzero if the face which fontconfig found ("found" is its family, "weight"
 * its weight) is a bold face of the family which was asked for. */
int
fontface_bold_usable(const char *family, const char *found, int weight);

#endif
