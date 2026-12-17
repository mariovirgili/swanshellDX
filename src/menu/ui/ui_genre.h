/**
 * swanshell is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * swanshell is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with swanshell. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef __UI_GENRE_H__
#define __UI_GENRE_H__

#include <stdbool.h>
#include <stdint.h>

// (SwanShellDX: the file browser's category filter, START + Y1)
#define GENRE_MAX 15

extern uint8_t ui_genre_filter, ui_genre_prev;

bool genre_db_seen(void);
const char *ui_genre_name(uint8_t genre);
uint16_t ui_genre_scan(uint16_t count, uint8_t want, uint16_t *counts);
uint8_t ui_genre_choose(uint16_t count);

#endif /* __UI_GENRE_H__ */
