// SPDX-License-Identifier: Apache-2.0
/* Host check of the OBEX framing used for Bluetooth sharing. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../components/app_share_port/private/obex.h"

static void feed_all(obex_reader_t *r, const uint8_t *bytes, size_t size, bool *done)
{
    size_t at = 0;
    while (at < size && !*done) {
        at += obex_reader_feed(r, bytes + at, 1, done);   /* byte by byte, like a slow link */
    }
}

int main(void)
{
    uint8_t packet[1024];
    assert(obex_connect_request(packet, sizeof(packet), 0x1000) == 7);
    assert(packet[0] == 0x80 && packet[2] == 7 && packet[3] == 0x10 && packet[5] == 0x10 && packet[6] == 0);

    /* CONNECT reply: success, max packet 0x0400, Connection ID 0x01020304. */
    const uint8_t reply[] = {0xA0, 0x00, 0x0C, 0x10, 0x00, 0x04, 0x00, 0xCB, 0x01, 0x02, 0x03, 0x04, 0x90};
    obex_reader_t r = {0};
    bool done = false;
    feed_all(&r, reply, sizeof(reply), &done);
    assert(done && r.have == 12);
    obex_response_t c;
    assert(obex_reader_parse(&r, true, &c));
    assert(c.code == 0xA0 && c.max_packet == 0x400 && c.has_connection_id && c.connection_id == 0x01020304);

    /* PUT 10000 bytes in 1000-byte packets and reassemble the body. */
    static uint8_t object[10000], body[10000];
    for (size_t i = 0; i < sizeof(object); ++i) {
        object[i] = (uint8_t)(i * 7);
    }
    static const char file_name[] = "NAME_SWARM_MOSAICO.gif";
    obex_put_t put;
    obex_put_begin(&put, object, sizeof(object), file_name, "image/gif", 1000, &c);
    size_t got = 0, packets = 0;
    bool final = false;
    while (!final) {
        const size_t n = obex_put_next(&put, packet, sizeof(packet), &final);
        assert(n > 0 && n <= 1000);
        assert(((packet[1] << 8) | packet[2]) == (int)n);
        assert(packet[0] == (final ? 0x82 : 0x02));
        assert(packet[3] == 0xCB);                          /* connection id first */
        size_t i = 8;
        if (packets == 0) {
            assert(packet[i] == 0x01);                       /* Name */
            const size_t name_len = (packet[i + 1] << 8) | packet[i + 2];
            /* Header id + length, then UTF-16BE characters with a terminator. */
            assert(name_len == 3 + 2 * sizeof(file_name) && packet[i + 4] == 'N');
            i += name_len;
            assert(packet[i] == 0x42 && memcmp(&packet[i + 3], "image/gif", 10) == 0);
            i += (packet[i + 1] << 8) | packet[i + 2];
            assert(packet[i] == 0xC3 && packet[i + 3] == 0x27 && packet[i + 4] == 0x10);   /* 10000 */
            i += 5;
        }
        assert(packet[i] == (final ? 0x49 : 0x48));
        const size_t chunk = ((packet[i + 1] << 8) | packet[i + 2]) - 3;
        assert(i + 3 + chunk == n);
        memcpy(body + got, &packet[i + 3], chunk);
        got += chunk;
        ++packets;
    }
    assert(got == sizeof(object) && memcmp(body, object, got) == 0);
    assert(obex_put_next(&put, packet, sizeof(packet), &final) == 0);

    /* An empty object is one final packet with an empty End-of-Body. */
    obex_put_begin(&put, object, 0, "A.png", "image/png", 255, NULL);
    const size_t n = obex_put_next(&put, packet, sizeof(packet), &final);
    assert(final && n > 0 && packet[0] == 0x82 && packet[n - 3] == 0x49 && packet[n - 1] == 3);

    /* A refusal and two replies arriving in one read. */
    const uint8_t two[] = {0xC3, 0x00, 0x03, 0x90, 0x00, 0x03};
    r = (obex_reader_t) {0};
    const size_t used = obex_reader_feed(&r, two, sizeof(two), &done);
    obex_response_t refused;
    assert(done && used == 3 && obex_reader_parse(&r, false, &refused) && refused.code == 0xC3);

    printf("obex: ok (%zu packets)\n", packets);
    return 0;
}
