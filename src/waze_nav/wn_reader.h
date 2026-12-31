/*
 * wn_reader - reads the turn card Waze shows on the CarPlay cockpit map: the
 * manoeuvre from the arrow's shape, the distance from its digits.
 *
 * Pure C on a grey picture, no I/O and no state between pictures, so the same
 * code runs on the unit and in the tests. Whatever it is not sure about is
 * "no reading": an empty head-up display is better than a wrong arrow.
 *
 * Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
 */
#ifndef WN_READER_H
#define WN_READER_H
#include <stdint.h>

typedef struct { const uint8_t *px; int w, h, stride; } wn_image;
typedef struct { int x, y, w, h; } wn_rect;

typedef enum {
    WN_NONE = 0,
    WN_STRAIGHT, WN_KEEP_LEFT, WN_KEEP_RIGHT,
    WN_SLIGHT_LEFT, WN_LEFT, WN_SHARP_LEFT,
    WN_SLIGHT_RIGHT, WN_RIGHT, WN_SHARP_RIGHT,
    WN_UTURN_LEFT, WN_UTURN_RIGHT,
    WN_ROUNDABOUT, WN_ARRIVE,
    WN_EXIT_NUMBER,     /* a roundabout of which only the exit's number is known */
    WN_TURNS
} wn_turn;

/* how far the reader got; everything but WN_OK is "no reading" */
typedef enum { WN_NO_CARD = 0, WN_NO_TEXT, WN_NO_ICON, WN_ODD_ICON, WN_OK } wn_status;

typedef struct {
    wn_status status;
    wn_turn turn;
    int angle;          /* the exit's direction, degrees: 0 straight on, 90 right, -90 left, +-180 back;
                         * WN_EXIT_NUMBER: the number */
    long meters;
    char text[16];      /* "1.2 km" */
    wn_rect card, icon; /* in the picture given */
    int light;          /* dark ink on a light card */
    char why[48];       /* for the log */
    uint32_t print;     /* of the picture on and round the card, from wn_print(); 0: not taken */
} wn_reading;

typedef struct wn_reader wn_reader;

/* A reader for pictures up to max_w x max_h; NULL without memory. */
wn_reader *wn_reader_new(int max_w, int max_h);
void wn_reader_free(wn_reader *r);

/* There are several ways to find a card. While none is in sight, try only n of them per picture, in turn, to spare the
 * processor; without this call every picture gets them all. */
void wn_reader_ways(wn_reader *r, int n);

/* A source may turn a picture into greys only where it is looked at. Then fill is called before the reader looks at the
 * pixels x..x+w-1, y..y+h-1 of the picture; step 2: only at those with even x and y. */
typedef void (*wn_fill)(void *who, int x, int y, int w, int h, int step);
void wn_reader_fill(wn_reader *r, wn_fill fill, void *who);

/* Reads the picture. Returns 1 when out->status is WN_OK. */
int wn_read(wn_reader *r, const wn_image *im, wn_reading *out);

/* The card and what is round it, and a number for the picture there: the same only for the same picture. */
wn_rect wn_round(const wn_image *im, const wn_rect *card);
uint32_t wn_print(const wn_image *im, const wn_rect *round);

/* Is there nothing at all at this place, no card, no writing, no map? Then the map's window is not in the picture. */
int wn_blank(const wn_image *im, const wn_rect *at);

/* The last picture's icon as rows of ' ' '.' '#', for the log (an icon the
 * reader does not know). Writes at most n bytes; no text or map is in it. */
void wn_icon_text(const wn_image *im, const wn_reading *rd, char *buf, int n);

const char *wn_turn_name(wn_turn t);
const char *wn_status_name(wn_status s);
#endif
