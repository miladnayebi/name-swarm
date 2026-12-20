// SPDX-License-Identifier: Apache-2.0
#pragma once
/* The small part of OBEX (IrDA OBEX 1.5) needed to push one file to a
 * phone's Object Push server: CONNECT, PUT in packets, DISCONNECT, and a
 * reader for the replies. Pure C; no I/O. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    OBEX_RESPONSE_CONTINUE = 0x90,
    OBEX_RESPONSE_SUCCESS = 0xA0,
    OBEX_RESPONSE_UNAUTHORIZED = 0xC1,
    OBEX_RESPONSE_FORBIDDEN = 0xC3,
    OBEX_RESPONSE_NOT_ACCEPTABLE = 0xC6,
    OBEX_RESPONSE_UNSUPPORTED_TYPE = 0xCF,
    OBEX_PACKET_MIN = 255,          /**< Smallest packet every peer accepts. */
    OBEX_READER_KEEP = 128,         /**< Reply bytes kept for parsing. */
};

typedef struct {
    uint8_t code;                   /**< Response code with the final bit. */
    uint16_t max_packet;            /**< From a CONNECT reply, else 0. */
    bool has_connection_id;
    uint32_t connection_id;
} obex_response_t;

/** Collects one reply from a byte stream. Zero-initialise before each reply. */
typedef struct {
    uint8_t bytes[OBEX_READER_KEEP];
    size_t have;                    /* bytes seen, including those not kept */
    uint16_t length;                /* from the header, 0 until known */
} obex_reader_t;

/** Feed stream bytes; returns how many were used (the rest belong to the next
 * reply). *done becomes true when a whole reply has arrived. */
size_t obex_reader_feed(obex_reader_t *reader, const uint8_t *data, size_t size, bool *done);
/** Parse a complete reply; `connect_reply` for the CONNECT answer layout. */
bool obex_reader_parse(const obex_reader_t *reader, bool connect_reply, obex_response_t *response);

/** CONNECT request offering `max_packet`; returns its length or 0 if `capacity` is short. */
size_t obex_connect_request(uint8_t *out, size_t capacity, uint16_t max_packet);
/** DISCONNECT request. */
size_t obex_disconnect_request(uint8_t *out, size_t capacity, const obex_response_t *connection);

/** One PUT of a whole object, split into packets. */
typedef struct {
    const uint8_t *data;
    size_t size;
    size_t sent;                    /* body bytes already packed */
    const char *name;               /* ASCII file name */
    const char *type;               /* MIME type */
    uint16_t packet_max;            /* negotiated packet size */
    bool has_connection_id;
    uint32_t connection_id;
    bool headers_sent;              /* Name/Type/Length went in the first packet */
    bool finished;                  /* the final packet was produced */
} obex_put_t;

void obex_put_begin(obex_put_t *put, const uint8_t *data, size_t size, const char *name, const char *type,
                    uint16_t packet_max, const obex_response_t *connection);
/** Build the next packet into `out` (capacity >= packet_max). Returns its
 * length, 0 when finished or on a bad argument; *final marks the last one. */
size_t obex_put_next(obex_put_t *put, uint8_t *out, size_t capacity, bool *final);
