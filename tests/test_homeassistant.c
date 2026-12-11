/* Host tests: MQTT packets, the metrics subset, the discovery messages, commands, the config and live events.
 * Built by `make test` with AddressSanitizer and UBSan; no console or broker needed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/art.h"
#include "../src/buf.h"
#include "../src/chain.h"
#include "../src/config.h"
#include "../src/discovery.h"
#include "../src/events.h"
#include "../src/http.h"
#include "../src/json.h"
#include "../src/measure.h"
#include "../src/mqtt.h"
#include "../src/notifications.h"
#include "../src/playtime.h"
#include "../src/power.h"
#include "../src/nanodns.h"
#include "../src/captures.h"
#include "../src/mediasrv.h"
#include "../src/pair.h"
#include "../src/mdns.h"
#include "../src/psn_merge.h"
#include "../src/psn_proto.h"
#include "../src/trophies.h"
#include "../src/sources.h"
#include "../src/collect/gta6_stats.h"
#include "gta6_fixture.h"
#include "../third_party/sqlite/sqlite3.h"
#include "../third_party/stb/stb_image_write.h"

#include <unistd.h>
#include <utime.h>
#include <sys/socket.h>
#include <sys/stat.h>

static int g_failures;

static void ok(const char* what, int condition)
{
	printf("%-58s %s\n", what, condition ? "ok" : "FAIL");
	if (!condition) g_failures++;
}

/* ------------------------------------------------------------------ MQTT */

static void test_mqtt(void)
{
	unsigned char len[4];
	size_t length = 0;
	ok("length: 0 is one byte", mqtt_encode_length(0, len) == 1 && len[0] == 0);
	ok("length: 127 is one byte", mqtt_encode_length(127, len) == 1 && len[0] == 0x7f);
	ok("length: 128 is two bytes (0x80 0x01)", mqtt_encode_length(128, len) == 2 && len[0] == 0x80 && len[1] == 0x01);
	ok("length: 16383 is two bytes", mqtt_encode_length(16383, len) == 2 && len[0] == 0xff && len[1] == 0x7f);
	ok("length: the maximum is four bytes", mqtt_encode_length(268435455, len) == 4);
	ok("length: above the maximum refused", mqtt_encode_length(268435456, len) == 0);
	const unsigned char two[] = { 0x80, 0x01 };
	ok("length: decodes 128", mqtt_decode_length(two, 2, &length) == 2 && length == 128);
	ok("length: needs more bytes", mqtt_decode_length(two, 1, &length) == 0);
	const unsigned char five[] = { 0xff, 0xff, 0xff, 0xff, 0x01 };
	ok("length: a fifth byte is malformed", mqtt_decode_length(five, 5, &length) == -1);

	static unsigned char out[1024];
	mqtt_options o = { "ps5-test", "user", "secret", "ps5/x/availability", "offline", 30 };
	size_t n = mqtt_build_connect(out, sizeof(out), &o);
	ok("connect: built", n > 0);
	ok("connect: type 1", out[0] == 0x10);
	ok("connect: protocol MQTT level 4", memcmp(out + 2, "\x00\x04MQTT\x04", 7) == 0);
	ok("connect: clean session, will retain, user, password", out[9] == (0x02 | 0x04 | 0x20 | 0x40 | 0x80));
	ok("connect: keepalive 30", out[10] == 0 && out[11] == 30);
	ok("connect: remaining length matches", out[1] == n - 2);
	mqtt_options anonymous = { "ps5-test", "", "", NULL, NULL, 30 };
	n = mqtt_build_connect(out, sizeof(out), &anonymous);
	ok("connect: no will, no user: clean session only", n > 0 && out[9] == 0x02);
	ok("connect: too small a buffer refused", mqtt_build_connect(out, 20, &o) == 0);

	n = mqtt_build_publish(out, sizeof(out), "a/b", "hello", 5, 1);
	ok("publish: retained QoS 0", n == 2 + 2 + 3 + 5 && out[0] == 0x31 && out[1] == 10);
	ok("publish: topic then payload", memcmp(out + 2, "\x00\x03" "a/bhello", 10) == 0);
	ok("publish: too large refused", mqtt_build_publish(out, 16, "a/b", "0123456789abcdef", 16, 0) == 0);
	static unsigned char big[2000];
	static char payload[300];
	memset(payload, 'x', sizeof(payload));
	n = mqtt_build_publish(big, sizeof(big), "t", payload, sizeof(payload), 0);
	ok("publish: two-byte length", n == 1 + 2 + 2 + 1 + 300 && big[1] == (303 % 128 | 0x80) && big[2] == 303 / 128);

	n = mqtt_build_subscribe(out, sizeof(out), 7, "ps5/x/command/#");
	ok("subscribe: type 8 with flags 2", n > 0 && out[0] == 0x82);
	ok("subscribe: packet id, filter, QoS 0", out[2] == 0 && out[3] == 7 && out[n - 1] == 0);

	int type;
	size_t offset, body;
	const unsigned char connack[] = { 0x20, 0x02, 0x00, 0x00 };
	ok("parse: connack", mqtt_parse_packet(connack, 4, &type, &offset, &body) == 4 && type == 2 && body == 2);
	ok("parse: incomplete waits", mqtt_parse_packet(connack, 3, &type, &offset, &body) == 0);
	const unsigned char huge[] = { 0x30, 0xff, 0xff, 0xff, 0x7f };
	ok("parse: a packet above the buffer refused", mqtt_parse_packet(huge, 5, &type, &offset, &body) == -1);
	n = mqtt_build_publish(out, sizeof(out), "ps5/x/command/beep", "PRESS", 5, 0);
	ok("parse: our own publish", mqtt_parse_packet(out, n, &type, &offset, &body) == (long)n && type == 3);

	/* Keepalive over a socket pair: the far end plays the broker. Times of 0 to 2 ms lie far in the past of the
	   monotonic clock. */
	int pair[2];
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0) {
		static mqtt m;
		memset(&m, 0, sizeof(m));
		m.fd = pair[0];
		m.keepalive_s = 1;
		unsigned char got[4] = { 0 };
		ok("keepalive: a PINGREQ after a quiet half interval", mqtt_poll(&m, 0, NULL, NULL) == 0 && read(pair[1], got, sizeof(got)) == 2 &&
		                                                          got[0] == 0xc0 && got[1] == 0 && m.last_ping_ms > 0);
		const unsigned char pingresp[2] = { 0xd0, 0 };
		ok("keepalive: the PINGRESP counts as heard", write(pair[1], pingresp, 2) == 2 && mqtt_poll(&m, 200, NULL, NULL) == 0 &&
		                                                  m.last_received_ms >= m.last_ping_ms);
		m.last_received_ms = 1, m.last_ping_ms = 2, m.last_sent_ms = 2;
		ok("keepalive: a PINGREQ unanswered for a keepalive drops the connection", mqtt_poll(&m, 0, NULL, NULL) == -1);
		close(pair[0]);
		close(pair[1]);
	}
}

/* --------------------------------------------------------------- sources */

static const char METRICS[] =
	"# HELP ps5_temperature_celsius Temperature reported by the console.\n"
	"ps5_temperature_celsius{sensor=\"cpu\"} 51\n"
	"ps5_temperature_celsius{sensor=\"soc0\"} 63\n"
	"ps5_temperature_celsius{sensor=\"soc1\"} 58\n"
	"ps5_power_rail_watts{rail=\"0\",name=\"gpu_core\"} 96.250\n"
	"ps5_power_rail_watts{rail=\"2\",name=\"cpu_soc\"} 100.000\n"
	"ps5_power_watts 220.461\n"
	"ps5_fan_duty_ratio 0.3301\n"
	"ps5_cpu_usage_ratio{core=\"0\"} 0.250\n"
	"ps5_cpu_usage_ratio{core=\"1\"} 0.750\n"
	"ps5_soc_clock_hertz{domain=\"19\",name=\"\"} 400000000\n"
	"ps5_soc_clock_hertz{domain=\"20\",name=\"gpu\"} 2150000000\n"
	"ps5_fps 59.9\n"
	"ps5_uptime_seconds 3600\n"
	"ps5_filesystem_avail_bytes{mountpoint=\"/mnt/usb0\",fstype=\"exfatfs\"} 439337484288\n"
	"ps5_filesystem_avail_bytes{mountpoint=\"/user\",fstype=\"ufs\"} 179000000000\n"
	"ps5_filesystem_size_bytes{mountpoint=\"/user\",fstype=\"ufs\"} 674000000000\n"
	"ps5_game_running 1\n"
	"ps5_game_info{title_id=\"PPSA00001\"} 1\n"
	"ps5_info{model=\"CFI-7121\",firmware=\"13.60\",system_version=\"13.590.001\"} 1\n"
	"ps5_exporter_build_info{version=\"0.3.0\"} 1\n"
	"ps5_network_info{device=\"lo0\",address=\"127.0.0.1\",mac=\"\",mtu=\"16384\"} 1\n"
	"ps5_network_info{device=\"eth0\",address=\"192.0.2.25\",mac=\"02:00:00:00:00:01\",mtu=\"1500\"} 1\n"
	"ps5_shadowmount_game_info{title_id=\"PPSA00002\",name=\"Other\",platform=\"ps5\",source_type=\"image\"} 1\n"
	"ps5_shadowmount_game_info{title_id=\"PPSA00001\",name=\"A \\\"quoted\\\" game\",platform=\"ps5\",source_type=\"folder\"} 1\n"
	"ps5_cpu_frequency_hertz 3500000000\n"
	"ps5_network_receive_bytes_total{device=\"lo0\"} 999000000\n"
	"ps5_network_receive_bytes_total{device=\"eth0\"} 2000000\n"
	"ps5_network_transmit_bytes_total{device=\"eth0\"} 1000000\n"
	"ps5_network_receive_bytes_total{device=\"wlan0\"} 500000\n"
	"ps5_direct_memory_bytes 5000000000\n"
	"ps5_direct_memory_largest_free_bytes 1000000000\n"
	"ps5_processes 120\n";

static void test_sources(void)
{
	readings r;
	memset(&r, 0, sizeof(r));
	sources_parse_metrics(METRICS, strlen(METRICS), &r);
	ok("metrics: hottest temperature", r.temperature.have && r.temperature.value == 63);
	ok("metrics: total power", r.power.have && r.power.value > 220.4 && r.power.value < 220.5);
	ok("metrics: GPU power is rail 0", r.gpu_power.have && r.gpu_power.value == 96.25);
	ok("metrics: fan in percent", r.fan.have && r.fan.value > 33.0 && r.fan.value < 33.1);
	ok("metrics: CPU load is the average in percent", r.cpu_load.have && r.cpu_load.value == 50.0);
	ok("metrics: GPU clock in MHz", r.gpu_clock.have && r.gpu_clock.value == 2150.0);
	ok("metrics: fps", r.fps.have && r.fps.value > 59.8);
	ok("metrics: free space on /user", r.free_space.have && r.free_space.value == 179000000000.0);
	ok("metrics: free space on USB; no extended storage", r.free_usb.have && r.free_usb.value == 439337484288.0 && !r.free_ext.have);
	ok("metrics: the game and its name", r.game_running && strcmp(r.game_id, "PPSA00001") == 0 &&
	                                         strcmp(r.game_name, "A \\\"quoted\\\" game") == 0);
	ok("metrics: model and firmware", strcmp(r.model, "CFI-7121") == 0 && strcmp(r.firmware, "13.60") == 0);
	ok("metrics: exporter version", strcmp(r.exporter_version, "0.3.0") == 0);
	ok("metrics: the network address, not loopback", strcmp(r.address, "192.0.2.25") == 0);
	ok("metrics: CPU and SoC temperatures", r.temp_cpu.value == 51 && r.temp_soc_max.value == 63 && r.temp_soc_avg.value == 60.5);
	ok("metrics: CPU clock in MHz", r.cpu_frequency.have && r.cpu_frequency.value == 3500.0);

	static detail d[DETAILS_MAX];
	int n = sources_parse_details(METRICS, strlen(METRICS), d, DETAILS_MAX);
	int found = 0;
	for (int i = 0; i < n; i++) {
		found += strcmp(d[i].object, "temp_soc1") == 0 && d[i].value == 58 && d[i].kind == DETAIL_TEMPERATURE;
		found += strcmp(d[i].object, "cpu_core_1") == 0 && d[i].value == 75.0;
		found += strcmp(d[i].object, "power_rail_0") == 0 && strcmp(d[i].name, "Power rail 0 (gpu_core)") == 0;
		found += strcmp(d[i].object, "memory_direct_used") == 0 && d[i].value == 4000.0;
		found += strcmp(d[i].object, "processes") == 0 && d[i].value == 120;
		found += strncmp(d[i].object, "net_", 4) == 0 || strcmp(d[i].object, "temp_cpu") == 0; /* must not be there */
	}
	/* soc0, soc1, two cores, two rails, direct memory, processes; no network counters */
	ok("details: one per sensor, core and rail", n == 8 && found == 5);
	ok("details: a short buffer is not overrun", sources_parse_details(METRICS, strlen(METRICS), d, 3) == 3);
	memset(&r, 0, sizeof(r));
	const char* odd = "ps5_network_info{device=\"x\",address=\"999.1.1.1\"} 1\n"
	                  "ps5_network_info{device=\"y\",address=\"10.0.0\"} 1\n";
	sources_parse_metrics(odd, strlen(odd), &r);
	ok("metrics: an address that is not IPv4 is left out", r.address[0] == 0);

	memset(&r, 0, sizeof(r));
	const char* none = "ps5_game_running 0\nps5_uptime_seconds 10\n";
	sources_parse_metrics(none, strlen(none), &r);
	ok("metrics: absent values stay unset", !r.power.have && !r.fps.have && !r.temperature.have);
	ok("metrics: no game", !r.game_running && r.game_id[0] == 0);
	memset(&r, 0, sizeof(r));
	const char* broken = "ps5_power_watts\nps5_fps {\n{}\n\n   \nps5_temperature_celsius{sensor=\"cpu\" 5\n";
	sources_parse_metrics(broken, strlen(broken), &r);
	ok("metrics: broken lines are skipped", !r.power.have && !r.fps.have);
}

/* ------------------------------------------------------------- discovery */

static int valid_json(const char* text)
{
	static json_document doc;
	return json_parse(&doc, text, strlen(text)) && doc.nodes[0].type == JSON_OBJECT;
}

static void test_discovery(void)
{
	measure_set(MEASURE_SAFE | 1u << M_GTA6 | 1u << M_GTA6_LINES_TASKS | 1u << M_GTA6_LINES_EXPLORATION |
	            1u << M_GTA6_LINES_ACTIVITIES); /* every entity sends a config */
	readings r;
	memset(&r, 0, sizeof(r));
	sources_parse_metrics(METRICS, strlen(METRICS), &r);
	r.exporter = true;
	static char storage[4096];
	char topic[192];
	int all_valid = 1, all_fit = 1, count = 0;
	for (int i = 0; i < discovery_count(); i++) {
		Buf b;
		buf_init(&b, storage, sizeof(storage));
		if (!discovery_message(i, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b)) break;
		count++;
		all_fit &= !b.truncated;
		/* json.c refuses fractions, which discovery does not use; it checks the structure. */
		if (!valid_json(storage)) {
			all_valid = 0;
			printf("  invalid: %s\n", storage);
		}
	}
	ok("discovery: one message per entity", count == discovery_count() && count >= 15);
	ok("discovery: every message fits", all_fit);
	ok("discovery: every message is a JSON object", all_valid);
	Buf b;
	buf_init(&b, storage, sizeof(storage));
	discovery_message(0, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
	ok("discovery: topic", strcmp(topic, "homeassistant/sensor/ps5_aabbccddeeff/temperature/config") == 0);
	ok("discovery: unique id and state topic", strstr(storage, "\"unique_id\":\"ps5_aabbccddeeff_temperature\"") &&
	                                               strstr(storage, "\"state_topic\":\"ps5/aabbccddeeff/state\""));
	ok("discovery: origin is PS Export Bridge", strstr(storage, "\"origin\":{\"name\":\"PS Export Bridge\"") &&
	                                     strstr(storage, "\"url\":\"https://github.com/corgan2222/ps-export-bridge\"") != NULL);
	ok("discovery: device with the model", strstr(storage, "\"model\":\"CFI-7121\"") != NULL &&
	                                         strstr(storage, "\"name\":\"PS5\",\"manufacturer\"") != NULL);
	char kept[sizeof(r.address)];
	snprintf(kept, sizeof(kept), "%s", r.address);
	snprintf(r.address, sizeof(r.address), "192.0.2.10");
	buf_init(&b, storage, sizeof(storage));
	discovery_message(0, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
	ok("discovery: the device links to the web page", strstr(storage, "\"configuration_url\":\"http://192.0.2.10:9161/\"}") != NULL &&
	                                                     valid_json(storage));
	r.address[0] = 0;
	buf_init(&b, storage, sizeof(storage));
	discovery_message(0, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
	ok("discovery: no link to the web page without an address", strstr(storage, "configuration_url") == NULL);
	snprintf(r.address, sizeof(r.address), "%s", kept);
	char clean[96];
	discovery_clean_title("EA SPORTS\xe2\x84\xa2 UFC\xe2\x84\xa2 6", clean, sizeof(clean));
	ok("titles: marks dropped, short capitals stay", strcmp(clean, "EA Sports UFC 6") == 0);
	discovery_clean_title("DEATH STRANDING DIRECTOR'S CUT", clean, sizeof(clean));
	ok("titles: listed short words change", strcmp(clean, "Death Stranding Director's Cut") == 0);
	discovery_clean_title("GOD OF WAR III", clean, sizeof(clean));
	ok("titles: listed words and roman numerals", strcmp(clean, "God Of War III") == 0);
	discovery_clean_title("Grand Theft Auto VI", clean, sizeof(clean));
	ok("titles: roman numerals stay", strcmp(clean, "Grand Theft Auto VI") == 0);
	discovery_clean_title("DAYS GONE REMASTERED\xc2\xae", clean, sizeof(clean));
	ok("titles: capitals", strcmp(clean, "Days Gone Remastered") == 0);
	discovery_clean_title("God of War Ragnar\xc3\xb6k \xc2\xa9 ", clean, sizeof(clean));
	ok("titles: words in small or mixed letters stay", strcmp(clean, "God of War Ragnar\xc3\xb6k") == 0);
	discovery_clean_title("STAR WARS Jedi: Survivor", clean, sizeof(clean));
	ok("titles: only words in capitals change", strcmp(clean, "Star Wars Jedi: Survivor") == 0);
	discovery_clean_title("FIFA 23-Troph\xc3\xa4" "en", clean, sizeof(clean));
	ok("titles: the trophy set's suffix goes", strcmp(clean, "Fifa 23") == 0);
	discovery_clean_title("Marvel's Wolverine: \"X\"", clean, sizeof(clean));
	ok("titles: apostrophe and quotes", strcmp(clean, "Marvel's Wolverine: \"X\"") == 0);
	discovery_set_device_name("Wohnzimmer");
	buf_init(&b, storage, sizeof(storage));
	discovery_message(0, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
	ok("discovery: the device name from the config", strstr(storage, "\"name\":\"Wohnzimmer\",\"manufacturer\"") != NULL);
	discovery_set_device_name("");
	buf_init(&b, storage, sizeof(storage));
	discovery_message(0, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
	ok("discovery: an empty name is PS5", strstr(storage, "\"name\":\"PS5\",\"manufacturer\"") != NULL);
	ok("discovery: default_entity_id, not object_id", strstr(storage, "\"default_entity_id\":\"sensor.ps5_temperature\"") &&
	                                                     strstr(storage, "object_id") == NULL);
	for (int i = 0; i < discovery_count(); i++) {
		buf_init(&b, storage, sizeof(storage));
		discovery_message(i, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
		if (strcmp(topic, "homeassistant/image/ps5_aabbccddeeff/game_art/config") == 0)
			ok("discovery: the game art image, available with the console",
			   strstr(storage, "\"image_topic\":\"ps5/aabbccddeeff/game_art\"") && !strstr(storage, "game_art/available") &&
			       !strstr(storage, "json_attributes_topic") &&
			       !strstr(storage, "command_topic"));
	}
	{
		static detail d[DETAILS_MAX];
		int n = sources_parse_details(METRICS, strlen(METRICS), d, DETAILS_MAX);
		int valid = n > 0;
		for (int i = 0; i < n; i++) {
			buf_init(&b, storage, sizeof(storage));
			valid &= discovery_detail_message(&d[i], "aabbccddeeff", &r, "0.1.0", topic, sizeof(topic), &b) && !b.truncated &&
			         valid_json(storage);
		}
		ok("details: every discovery message is a JSON object", valid);
		buf_init(&b, storage, sizeof(storage));
		discovery_detail_message(&d[0], "aabbccddeeff", &r, "0.1.0", topic, sizeof(topic), &b);
		ok("details: topic and state", strcmp(topic, "homeassistant/sensor/ps5_aabbccddeeff/temp_soc0/config") == 0 &&
		                                   strstr(storage, "\"state_topic\":\"ps5/aabbccddeeff/details\"") != NULL);
		buf_init(&b, storage, sizeof(storage));
		discovery_details_state(d, n, &b);
		ok("details: the state holds each value", strstr(storage, "\"temp_soc0\":63.0") && strstr(storage, "\"processes\":120}"));
	}

	/* The power buttons: there with power actions on, an empty (removing) config without; nothing else changes. */
	int buttons_on = 0, emptied = 0, others_kept = 1;
	for (int i = 0; i < discovery_count(); i++) {
		Buf on, off;
		static char a[4096], z[4096];
		buf_init(&on, a, sizeof(a));
		buf_init(&off, z, sizeof(z));
		discovery_message(i, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &on);
		const int power = strstr(topic, "/rest/config") != NULL || strstr(topic, "/power_off/config") != NULL;
		discovery_message(i, "aabbccddeeff", &r, false, "0.1.0", topic, sizeof(topic), &off);
		if (power) {
			buttons_on += strstr(a, "\"command_topic\":\"ps5/aabbccddeeff/command/") != NULL &&
			              strstr(a, "\"payload_press\":\"PRESS\"") != NULL;
			emptied += z[0] == 0;
		} else if (strcmp(a, z) != 0) {
			others_kept = 0;
		}
		if (strstr(topic, "/ip_address/config"))
			ok("discovery: the IP address keeps its value (no availability)", strstr(a, "availability") == NULL);
	}
	ok("discovery: rest mode and power off buttons with power actions on", buttons_on == 2);
	ok("discovery: both removed with power actions off", emptied == 2);
	ok("discovery: the other entities do not depend on it", others_kept);

	int events_found = 0;
	for (int i = 0; i < discovery_count(); i++) {
		buf_init(&b, storage, sizeof(storage));
		discovery_message(i, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
		if (strcmp(topic, "homeassistant/event/ps5_aabbccddeeff/trophy/config") == 0)
			ok("discovery: the trophy event's topic and grades",
			   strstr(storage, "\"state_topic\":\"ps5/aabbccddeeff/event/trophy\"") &&
			       strstr(storage, "\"event_types\":[\"bronze\",\"silver\",\"gold\",\"platinum\"]") &&
			       strstr(storage, "command_topic") == NULL);
		events_found += strncmp(topic, "homeassistant/event/", 20) == 0;
	}
	ok("discovery: five event entities (trophy, download, game, storage, psn)", events_found == 5);
	{
		/* Trophies off: their entities get empty configs (removed), the trophy event stays. */
		int emptied = 0, kept_event = 0;
		discovery_set_trophies(false);
		for (int i = 0; i < discovery_count(); i++) {
			buf_init(&b, storage, sizeof(storage));
			discovery_message(i, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
			if (strstr(topic, "/trophy_progress/") || strstr(topic, "/trophy_games/") || strstr(topic, "/last_trophy/") ||
			    strstr(topic, "/trophy_icon/"))
				emptied += storage[0] == 0;
			if (strstr(topic, "/event/") && strstr(topic, "/trophy/")) kept_event += storage[0] != 0;
		}
		discovery_set_trophies(true);
		ok("discovery: trophies off removes their four entities, not the event", emptied == 4 && kept_event == 1);
	}
	for (int i = 0; i < discovery_count(); i++) {
		buf_init(&b, storage, sizeof(storage));
		discovery_message(i, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
		/* An MQTT notify template gets the message only: a template naming a title fails every message. */
		if (strcmp(topic, "homeassistant/notify/ps5_aabbccddeeff/notify/config") == 0)
			ok("discovery: the notification sends the message as it is", !strstr(storage, "command_template") &&
			                                                                 strstr(storage, "\"command_topic\":\"ps5/aabbccddeeff/command/notify\""));
		if (strcmp(topic, "homeassistant/sensor/ps5_aabbccddeeff/free_ext/config") == 0)
			ok("discovery: a drive's free space carries its size as an attribute",
			   strstr(storage, "\"json_attributes_topic\":\"ps5/aabbccddeeff/state\"") &&
			       strstr(storage, "{{ {'total': value_json.size_ext} | tojson }}"));
		if (strcmp(topic, "homeassistant/sensor/ps5_aabbccddeeff/fan/config") == 0)
			ok("discovery: other sensors carry no attributes", !strstr(storage, "json_attributes"));
	}

	buf_init(&b, storage, sizeof(storage));
	discovery_state(&r, &b);
	ok("state: valid JSON with the escaped name", strstr(storage, "\"game\":\"A \\\"quoted\\\" game\"") != NULL);
	ok("state: the IP address", strstr(storage, "\"ip_address\":\"192.0.2.25\"") != NULL);
	ok("state: values", strstr(storage, "\"power\":220.5") && strstr(storage, "\"gpu_clock\":2150") && strstr(storage, "\"free_space\":179.0") &&
	                         strstr(storage, "\"free_usb\":439.3") && strstr(storage, "\"free_ext\":null"));
	ok("state: a drive's size, null without the figure", strstr(storage, "\"size_space\":674.0") && strstr(storage, "\"size_usb\":null"));
	ok("state: game running", strstr(storage, "\"game_running\":true") != NULL);
	ok("state: the basic additions", strstr(storage, "\"temp_cpu\":51") && strstr(storage, "\"temp_soc_avg\":60.5") &&
	                                     strstr(storage, "\"cpu_frequency\":3500") && !strstr(storage, "net_"));
	memset(&r, 0, sizeof(r));
	buf_init(&b, storage, sizeof(storage));
	discovery_state(&r, &b);
	ok("state: no readings, all null", strstr(storage, "\"power\":null") && strstr(storage, "\"game\":null") &&
	                                       strstr(storage, "\"ip_address\":null"));
	measure_set(MEASURE_SAFE);
}

/* -------------------------------------------------------------- commands */

static command cmd(const char* topic, const char* payload)
{
	return discovery_command("aabbccddeeff", topic, strlen(topic), (const unsigned char*)payload, strlen(payload));
}

static void test_commands(void)
{
	command c = cmd("ps5/aabbccddeeff/command/notify", "Someone is at the door");
	ok("notify: text", c.kind == COMMAND_NOTIFY && strcmp(c.text, "Someone is at the door") == 0);
	ok("notify: UTF-8 accepted", cmd("ps5/aabbccddeeff/command/notify", "Er staat iemand aan de deur \xF0\x9F\x9A\xAA").kind == COMMAND_NOTIFY);
	ok("notify: broken UTF-8 refused", cmd("ps5/aabbccddeeff/command/notify", "bad \xC3").kind == COMMAND_NONE);
	ok("notify: control characters refused", cmd("ps5/aabbccddeeff/command/notify", "a\x07" "b").kind == COMMAND_NONE);
	ok("notify: empty refused", cmd("ps5/aabbccddeeff/command/notify", "").kind == COMMAND_NONE);
	static char longer[300];
	memset(longer, 'a', sizeof(longer) - 1);
	ok("notify: over 256 bytes refused", cmd("ps5/aabbccddeeff/command/notify", longer).kind == COMMAND_NONE);
	c = cmd("ps5/aabbccddeeff/command/notify", "{\"title\":\"Deurbel\",\"message\":\"Er staat iemand\\nvoor de deur\"}");
	ok("notify: JSON with a title", c.kind == COMMAND_NOTIFY && strcmp(c.title, "Deurbel") == 0 &&
	                                   strcmp(c.text, "Er staat iemand\nvoor de deur") == 0);
	c = cmd("ps5/aabbccddeeff/command/notify", "{\"title\":null,\"message\":\"No title\"}");
	ok("notify: JSON without a title", c.kind == COMMAND_NOTIFY && c.title[0] == 0 && strcmp(c.text, "No title") == 0);
	ok("notify: JSON without a message refused", cmd("ps5/aabbccddeeff/command/notify", "{\"title\":\"x\"}").kind == COMMAND_NONE);
	ok("notify: \\u escapes refused", cmd("ps5/aabbccddeeff/command/notify", "{\"message\":\"\\u0007\"}").kind == COMMAND_NONE);
	ok("notify: broken JSON refused", cmd("ps5/aabbccddeeff/command/notify", "{\"message\":").kind == COMMAND_NONE);
	c = cmd("ps5/aabbccddeeff/command/notify", "{\"title\":\"Door\",\"message\":\"Ring\",\"image\":\"http:\\/\\/ha.local:8123\\/api\\/camera_proxy\\/camera.door?token=ab12\"}");
	ok("notify: a picture for the icon", c.kind == COMMAND_NOTIFY && strcmp(c.image, "http://ha.local:8123/api/camera_proxy/camera.door?token=ab12") == 0);
	ok("notify: no picture is the default", cmd("ps5/aabbccddeeff/command/notify", "{\"message\":\"x\"}").image[0] == 0);
	ok("notify: the middle square by default, all with contain",
	   cmd("ps5/aabbccddeeff/command/notify", "{\"message\":\"x\",\"image\":\"http://a/b\"}").image_cover &&
	       !cmd("ps5/aabbccddeeff/command/notify", "{\"message\":\"x\",\"image\":\"http://a/b\",\"image_fit\":\"contain\"}").image_cover);
	ok("notify: only http pictures", cmd("ps5/aabbccddeeff/command/notify", "{\"message\":\"x\",\"image\":\"https://a/b.png\"}").kind == COMMAND_NONE &&
	                                     cmd("ps5/aabbccddeeff/command/notify", "{\"message\":\"x\",\"image\":\"file:///etc\"}").kind == COMMAND_NONE);
	char pw[64];
	/* "any:s3cret pass" and "ps5:" in base64 */
	ok("basic auth: the password, the user ignored",
	   http_basic_password("GET / HTTP/1.1\r\nHost: x\r\nAuthorization: Basic YW55OnMzY3JldCBwYXNz\r\n\r\n", pw, sizeof(pw)) &&
	       strcmp(pw, "s3cret pass") == 0);
	ok("basic auth: an empty password", http_basic_password("GET / HTTP/1.1\r\nauthorization: basic cHM1Og==\r\n\r\n", pw, sizeof(pw)) &&
	                                        pw[0] == 0);
	ok("basic auth: none, or not Basic", !http_basic_password("GET / HTTP/1.1\r\nHost: x\r\n\r\n", pw, sizeof(pw)) &&
	                                         !http_basic_password("GET / HTTP/1.1\r\nAuthorization: Bearer abc\r\n\r\n", pw, sizeof(pw)) &&
	                                         !http_basic_password("GET / HTTP/1.1\r\nAuthorization: Basic bm9jb2xvbg==\r\n\r\n", pw, sizeof(pw)));
	char host[64], path[128];
	int port = 0;
	ok("url: host, port and path", http_parse_url("http://ha.local:8123/api/x?t=1", host, sizeof(host), &port, path, sizeof(path)) &&
	                                   strcmp(host, "ha.local") == 0 && port == 8123 && strcmp(path, "/api/x?t=1") == 0);
	ok("url: port 80 and / by default", http_parse_url("http://10.0.0.5", host, sizeof(host), &port, path, sizeof(path)) &&
	                                        port == 80 && strcmp(path, "/") == 0);
	ok("url: refused", !http_parse_url("https://a/b", host, sizeof(host), &port, path, sizeof(path)) &&
	                       !http_parse_url("http://:80/x", host, sizeof(host), &port, path, sizeof(path)) &&
	                       !http_parse_url("http://a b/x", host, sizeof(host), &port, path, sizeof(path)) &&
	                       !http_parse_url("http://a:99999/x", host, sizeof(host), &port, path, sizeof(path)) &&
	                       !http_parse_url("http://a/x y", host, sizeof(host), &port, path, sizeof(path)));
	ok("host: no browser headers, any host", http_local_host("GET / HTTP/1.1\r\nHost: evil.example.com\r\n\r\n") &&
	                                             http_local_host("GET / HTTP/1.1\r\n\r\n"));
	ok("host: a browser on an address or a local name",
	   http_local_host("GET / HTTP/1.1\r\nHost: 192.168.1.23:9161\r\nSec-Fetch-Mode: cors\r\n\r\n") &&
	       http_local_host("GET / HTTP/1.1\r\nHost: [fe80::1]:9161\r\nOrigin: http://[fe80::1]:9161\r\n\r\n") &&
	       http_local_host("GET / HTTP/1.1\r\nHost: localhost:9161\r\nsec-fetch-site: same-origin\r\n\r\n") &&
	       http_local_host("GET / HTTP/1.1\r\nHost: ps5\r\nOrigin: http://ps5\r\n\r\n") &&
	       http_local_host("GET / HTTP/1.1\r\nHost: ps-export-bridge-aabbcc.local.\r\nOrigin: x\r\n\r\n") &&
	       http_local_host("GET / HTTP/1.1\r\nHost: ps5.fritz.box:9161\r\nOrigin: x\r\n\r\n") &&
	       http_local_host("GET / HTTP/1.1\r\nHost: ps5.Home.Arpa\r\nOrigin: x\r\n\r\n"));
	ok("host: a browser on a public name, or none, is refused",
	   !http_local_host("POST /api/command/power_off HTTP/1.1\r\nHost: evil.example.com:9161\r\nOrigin: http://evil.example.com:9161\r\n\r\n") &&
	       !http_local_host("GET / HTTP/1.1\r\nHost: x.evillocal\r\nSec-Fetch-Dest: document\r\n\r\n") &&
	       !http_local_host("GET / HTTP/1.1\r\nOrigin: x\r\n\r\n") && !http_local_host("GET / HTTP/1.1\r\nHost: [nope]\r\nOrigin: x\r\n\r\n") &&
	       !http_local_host("GET / HTTP/1.1\r\nHost: a b.local\r\nOrigin: x\r\n\r\n"));
	size_t want = 1;
	ok("content length: a plain number", http_body_length("POST / HTTP/1.0\r\nContent-Length: 12\r\n\r\n", 8192, &want) == 0 && want == 12);
	ok("content length: none is 0", http_body_length("GET / HTTP/1.0\r\nHost: x\r\n\r\n", 8192, &want) == 0 && want == 0);
	ok("content length: a sign or text is refused",
	   http_body_length("POST / HTTP/1.0\r\nContent-Length: -1\r\n\r\n", 8192, &want) == 400 &&
	       http_body_length("POST / HTTP/1.0\r\nContent-Length: +5\r\n\r\n", 8192, &want) == 400 &&
	       http_body_length("POST / HTTP/1.0\r\nContent-Length: 12abc\r\n\r\n", 8192, &want) == 400);
	ok("content length: too large, also near the top of size_t",
	   http_body_length("POST / HTTP/1.0\r\nContent-Length: 9000\r\n\r\n", 8192, &want) == 413 &&
	       http_body_length("POST / HTTP/1.0\r\nContent-Length: 18446744073709551615\r\n\r\n", 8192, &want) == 413 &&
	       http_body_length("POST / HTTP/1.0\r\nContent-Length: 99999999999999999999999\r\n\r\n", 8192, &want) == 413);
	ok("beep and blink are gone", cmd("ps5/aabbccddeeff/command/beep", "PRESS").kind == COMMAND_NONE &&
	                              cmd("ps5/aabbccddeeff/command/blink", "PRESS").kind == COMMAND_NONE);
	ok("the light colour is gone", cmd("ps5/aabbccddeeff/command/colour", "Purple").kind == COMMAND_NONE);
	ok("rest mode on PRESS", cmd("ps5/aabbccddeeff/command/rest", "PRESS").kind == COMMAND_REST);
	ok("power off on PRESS", cmd("ps5/aabbccddeeff/command/power_off", "PRESS").kind == COMMAND_POWER_OFF);
	ok("rest mode: anything but PRESS refused", cmd("ps5/aabbccddeeff/command/rest", "press").kind == COMMAND_NONE &&
	                                                cmd("ps5/aabbccddeeff/command/rest", "").kind == COMMAND_NONE &&
	                                                cmd("ps5/aabbccddeeff/command/power_off", "PRESS!").kind == COMMAND_NONE);
	const char* why;
	ok("power: refused while switched off", !power_allowed(false, 0, 50000, &why) && strstr(why, "off") != NULL);
	ok("power: allowed when on", power_allowed(true, 0, 50000, &why) && why[0] == 0);
	ok("power: one per 10 seconds", !power_allowed(true, 45000, 50000, &why) && power_allowed(true, 40000, 50000, &why));
	ok("another console's topic ignored", cmd("ps5/000000000000/command/rest", "PRESS").kind == COMMAND_NONE);
	ok("unknown action ignored", cmd("ps5/aabbccddeeff/command/reboot", "PRESS").kind == COMMAND_NONE);
	ok("the prefix alone ignored", cmd("ps5/aabbccddeeff/command/", "x").kind == COMMAND_NONE);
}

/* ---------------------------------------------------------------- config */

static void test_config(void)
{
	config c;
	char error[128];
	config_defaults(&c);
	ok("config: defaults are not ready", !config_ready(&c) && c.port == 1883 && c.interval == 10);
	ok("config: power actions are on by default", c.power_actions);
	ok("config: MQTT is the way by default", strcmp(c.link, "mqtt") == 0);
	{
		const char* way = "{\"link\":\"integration\"}";
		ok("config: the integration as the way", config_parse(way, strlen(way), &c, error, sizeof(error)) &&
		                                             strcmp(c.link, "integration") == 0);
		const char* wrong = "{\"link\":\"carrier pigeon\"}";
		ok("config: an unknown way is refused", !config_parse(wrong, strlen(wrong), &c, error, sizeof(error)) &&
		                                            strstr(error, "link") != NULL);
		config_defaults(&c);
	}
	ok("config: 60 s between messages without a game", c.interval_idle == 60);
	ok("config: the device is called PS5", strcmp(c.device_name, "PS5") == 0);
	ok("config: trophies are sent by default", c.trophies);
	ok("config: the web page is open by default", c.web_password[0] == 0);
	const char* good = "{\"host\":\"192.168.1.10\",\"username\":\"ps5\",\"password\":\"s3cret!\",\"interval\":15}";
	ok("config: a valid config", config_parse(good, strlen(good), &c, error, sizeof(error)) && config_ready(&c) &&
	                                 c.interval == 15 && strcmp(c.password, "s3cret!") == 0);
	const char* same_host = "{\"host\":\"192.168.1.10\",\"interval\":15}";
	ok("config: a field left out keeps its value",
	   config_parse(same_host, strlen(same_host), &c, error, sizeof(error)) && strcmp(c.password, "s3cret!") == 0);
	const char* new_host = "{\"host\":\"homeassistant.local\"}";
	ok("config: another broker without a password drops the stored one, not the user",
	   config_parse(new_host, strlen(new_host), &c, error, sizeof(error)) && c.password[0] == 0 &&
	       strcmp(c.username, "ps5") == 0 && strcmp(c.host, "homeassistant.local") == 0);
	const char* with_password = "{\"host\":\"homeassistant.local\",\"password\":\"s3cret!\"}";
	ok("config: the password given with the broker", config_parse(with_password, strlen(with_password), &c, error, sizeof(error)) &&
	                                                   strcmp(c.password, "s3cret!") == 0);
	const char* bad[] = {
		"{\"host\":\"evil host\"}", "{\"host\":\"\"}", "{\"port\":0}", "{\"port\":70000}", "{\"interval\":1}", "{\"interval_idle\":601}", "{\"device_name\":\"\"}", "{\"device_name\":\"a\\\"b\"}", "{\"interval_idle\":\"60\"}",
		"{\"password\":\"with \\\"quote\"}", "{\"username\":5}", "[]", "not json",
		"{\"power_actions\":1}", "{\"power_actions\":\"true\"}", "{\"detail\":\"full\"}", "{\"detail\":true}",
	};
	int refused = 1;
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		config before = c;
		if (config_parse(bad[i], strlen(bad[i]), &c, error, sizeof(error)) || memcmp(&before, &c, sizeof(c)) != 0) {
			refused = 0;
			printf("  accepted: %s\n", bad[i]);
		}
	}
	ok("config: invalid ones refused and nothing changed", refused);
	const char* power_on = "{\"power_actions\":true}";
	ok("config: power actions switched on", config_parse(power_on, strlen(power_on), &c, error, sizeof(error)) &&
	                                           c.power_actions && strcmp(c.password, "s3cret!") == 0);
	ok("config: measurements default to the safe set", c.measure == MEASURE_SAFE);
	ok("config: basic by default", !c.extended);
	const char* named = "{\"device_name\":\"Wohnzimmer PS5\"}";
	ok("config: the device name", config_parse(named, strlen(named), &c, error, sizeof(error)) &&
	                               strcmp(c.device_name, "Wohnzimmer PS5") == 0);
	const char* idle = "{\"interval_idle\":120}";
	ok("config: the rate without a game", config_parse(idle, strlen(idle), &c, error, sizeof(error)) &&
	                                          c.interval_idle == 120 && c.interval == 15);
	const char* off = "{\"games_off\":\"NPWR21085_00,PPSA38500\"}";
	ok("config: unticked games", config_parse(off, strlen(off), &c, error, sizeof(error)) &&
	                                 strcmp(c.games_off, "NPWR21085_00,PPSA38500") == 0);
	const char* off_bad = "{\"games_off\":\"../x\"}";
	ok("config: unticked games are IDs only", !config_parse(off_bad, strlen(off_bad), &c, error, sizeof(error)) &&
	                                              strcmp(c.games_off, "NPWR21085_00,PPSA38500") == 0);
	const char* web = "{\"web_password\":\"geheim 1\"}";
	ok("config: a web page password", config_parse(web, strlen(web), &c, error, sizeof(error)) && strcmp(c.web_password, "geheim 1") == 0);
	const char* no_trophies = "{\"trophies\":false}";
	ok("config: trophies switched off", config_parse(no_trophies, strlen(no_trophies), &c, error, sizeof(error)) && !c.trophies);
	const char* extended = "{\"detail\":\"extended\"}";
	ok("config: extended values switched on", config_parse(extended, strlen(extended), &c, error, sizeof(error)) && c.extended);
	{
		/* Measurements chosen before a broker is set: the saved file loads again. */
		config none;
		config_defaults(&none);
		none.measure = (1u << M_INFO) | (1u << M_FAN);
		config back;
		ok("config: saved without a broker loads again", config_save(&none, error, sizeof(error)) &&
		                                                     config_load(&back, error, sizeof(error)) &&
		                                                     back.measure == none.measure && back.host[0] == 0);
	}
	const char* measure = "{\"measure\":\"info,fps,cpu_load\"}";
	ok("config: measurements switched", config_parse(measure, strlen(measure), &c, error, sizeof(error)) &&
	                                        c.measure == ((1u << M_INFO) | (1u << M_FPS) | (1u << M_CPU_LOAD)));
	const char* unknown = "{\"measure\":\"info,warp_drive\"}";
	unsigned before = c.measure;
	ok("config: an unknown measurement is refused", !config_parse(unknown, strlen(unknown), &c, error, sizeof(error)) &&
	                                                    c.measure == before);
	char csv[400];
	measure_csv(MEASURE_SAFE, csv, sizeof(csv));
	unsigned back = 0;
	ok("measure: names and mask round-trip", measure_parse(csv, strlen(csv), &back) && back == MEASURE_SAFE &&
	                                             strncmp(csv, "info,temperatures,", 18) == 0);
	ok("config: save", config_save(&c, error, sizeof(error)));
	config loaded;
	ok("config: load what was saved", config_load(&loaded, error, sizeof(error)) && memcmp(&loaded, &c, sizeof(c)) == 0);
	char text[512];
	config_public_json(&c, text, sizeof(text));
	ok("config: the public view hides the password", strstr(text, "s3cret") == NULL && strstr(text, "\"password_set\":true"));
	ok("config: the public view hides the web password", strstr(text, "geheim") == NULL && strstr(text, "\"web_password_set\":true"));
	ok("config: the public view says whether power actions are on", strstr(text, "\"power_actions\":true") != NULL);
	ok("config: the public view lists the measurements", strstr(text, "\"measure\":\"info,cpu_load,fps\"") != NULL);
	ok("config: the public view says the detail", strstr(text, "\"detail\":\"extended\"") != NULL);
	ok("config: the public view has the device name", strstr(text, "\"device_name\":\"Wohnzimmer PS5\"") != NULL);
	ok("config: the public view has both rates", strstr(text, "\"interval\":15,\"interval_idle\":120") != NULL);
	remove(CONFIG_PATH);

	/* The data folder of earlier versions: /data/ps5-ha first, else /data/ps5-homeassistant. */
	mkdir("build/migrate_old", 0755);
	mkdir("build/migrate_older", 0755);
	FILE* f = fopen("build/migrate_old/config.json", "w");
	if (f) fputs("old", f), fclose(f);
	f = fopen("build/migrate_older/config.json", "w");
	if (f) fputs("older", f), fclose(f);
	char got[16] = "";
	ok("config: migrate from the old folder first", config_migrate("build/migrate_old", "build/migrate_older") &&
	                                                    (f = fopen(CONFIG_PATH, "r")) != NULL &&
	                                                    fgets(got, sizeof(got), f) && strcmp(got, "old") == 0);
	if (f) fclose(f);
	ok("config: no migration while config.json exists", !config_migrate("build/migrate_old", "build/migrate_older"));
	remove(CONFIG_PATH);
	got[0] = 0;
	f = NULL;
	ok("config: migrate from the older folder when the old one is missing",
	   config_migrate("build/migrate_none", "build/migrate_older") && (f = fopen(CONFIG_PATH, "r")) != NULL &&
	       fgets(got, sizeof(got), f) && strcmp(got, "older") == 0);
	if (f) fclose(f);
	remove(CONFIG_PATH);
	ok("config: nothing to migrate", !config_migrate("build/migrate_none", "build/migrate_nothing"));
	remove("build/migrate_old/config.json");
	remove("build/migrate_older/config.json");
	rmdir("build/migrate_old");
	rmdir("build/migrate_older");
}

/* ---------------------------------------------------------------- events */

static notification_row row(long long id, long long updated_ms, const char* channel, const char* use_case)
{
	notification_row n;
	memset(&n, 0, sizeof(n));
	n.id = id;
	n.updated_ms = updated_ms;
	snprintf(n.channel, sizeof(n.channel), "%s", channel);
	snprintf(n.use_case, sizeof(n.use_case), "%s", use_case);
	return n;
}

static notification_row trophy_row(long long id, long long updated_ms, const char* grade, const char* name)
{
	notification_row n = row(id, updated_ms, "Trophies", "NUC55");
	snprintf(n.grade, sizeof(n.grade), "%s", grade);
	snprintf(n.trophy_name, sizeof(n.trophy_name), "%s", name);
	snprintf(n.trophy_id, sizeof(n.trophy_id), "7");
	snprintf(n.np_comm_id, sizeof(n.np_comm_id), "NPWR00001_00");
	return n;
}

static void test_events(void)
{
	const long long now = 1800000000000LL;
	event_state s;
	events_init(&s);
	console_event out[8];
	{
		/* The web interface's test trophy: one row, straight through, no baseline needed. */
		notification_row t = trophy_row(1, now, "Gold", "Test trophy from PS Export Bridge");
		snprintf(t.description, sizeof(t.description), "Your \"journey\" starts");
		snprintf(t.set_name, sizeof(t.set_name), "EA SPORTS UFC 6");
		snprintf(t.progress, sizeof(t.progress), "1 %%");
		static char text[1024];
		Buf tb;
		buf_init(&tb, text, sizeof(text));
		t.unlocked[0] = 3, t.unlocked[1] = 1, t.unlocked[2] = 0, t.unlocked[3] = 0;
		discovery_last_trophy(&t, 55, &tb);
		ok("last trophy: name, grade, escaped description, game, progress, time",
		   strstr(text, "\"trophy\":\"Test trophy from PS Export Bridge\"") && strstr(text, "\"grade\":\"gold\"") &&
		       strstr(text, "\"description\":\"Your \\\"journey\\\" starts\"") && strstr(text, "\"game\":\"EA SPORTS UFC 6\"") &&
		       strstr(text, "\"progress\":\"1 %\"") && strstr(text, "\"earned\":\"2027-01-15T08:00:00Z\"") &&
		       strstr(text, "\"earned_bronze\":3") && strstr(text, "\"earned_total\":4,\"trophies\":55}"));
		ok("events: a single row gives its trophy", events_from_row(&s, &t, &out[0]) == 1 &&
		                                               strcmp(out[0].object, "trophy") == 0 &&
		                                               strstr(out[0].payload, "\"event_type\":\"gold\"") &&
		                                               strstr(out[0].payload, "\"trophy\":\"Test trophy from PS Export Bridge\""));
		events_init(&s);
	}

	notification_row old[] = { trophy_row(10, now - 1000, "Bronze", "Old one"), row(11, now - 500, "Downloads", "NUC240") };
	ok("events: the baseline sends nothing", events_from_notifications(&s, old, 2, now, out, 8) == 0);
	ok("events: the baseline sets the cursor", s.last_id == 11 && s.last_updated_ms == now - 500);
	ok("events: rows seen before send nothing", events_from_notifications(&s, old, 2, now, out, 8) == 0);

	notification_row gold = trophy_row(12, now - 100, "Gold", "A \"quoted\" trophy");
	int n = events_from_notifications(&s, &gold, 1, now, out, 8);
	ok("events: a new gold trophy", n == 1 && strcmp(out[0].object, "trophy") == 0 &&
	                                    strstr(out[0].payload, "\"event_type\":\"gold\"") != NULL);
	ok("events: the trophy's name escaped, id and set", strstr(out[0].payload, "\"trophy\":\"A \\\"quoted\\\" trophy\"") &&
	                                                         strstr(out[0].payload, "\"trophy_id\":\"7\"") &&
	                                                         strstr(out[0].payload, "\"trophy_set\":\"NPWR00001_00\""));
	ok("events: the payload is a JSON object", valid_json(out[0].payload));

	notification_row mixed[5];
	mixed[0] = row(13, now - 90, "Downloads", "IDC"); /* a homebrew notification, ours included */
	mixed[1] = row(14, now - 80, "Downloads", "NUC240");
	snprintf(mixed[1].title_id, sizeof(mixed[1].title_id), "PPSA00002");
	snprintf(mixed[1].message, sizeof(mixed[1].message), "Installed.");
	mixed[2] = row(15, now - EVENTS_MAX_AGE_MS - 1, "Downloads", "NUC246"); /* too old after an outage */
	mixed[3] = row(16, now - 70, "SystemFeedback", "NUC411");
	mixed[4] = trophy_row(17, now - 60, "Diamond", "Unknown grade");
	n = events_from_notifications(&s, mixed, 5, now, out, 8);
	ok("events: only the install is sent", n == 1 && strcmp(out[0].object, "download") == 0 &&
	                                           strstr(out[0].payload, "\"event_type\":\"installed\"") &&
	                                           strstr(out[0].payload, "\"title_id\":\"PPSA00002\"") &&
	                                           strstr(out[0].payload, "\"message\":\"Installed.\""));
	ok("events: the cursor passes every row, sent or not", s.last_id == 17);
	ok("events: an unknown trophy grade is noted", strstr(s.skipped, "Diamond") != NULL);
	notification_row other = row(18, now, "Downloads", "NUC999");
	n = events_from_notifications(&s, &other, 1, now, out, 8);
	ok("events: an unknown download kind is other", n == 1 && strstr(out[0].payload, "\"event_type\":\"other\""));

	/* Games, from ps5-exporter's readings. */
	readings r;
	memset(&r, 0, sizeof(r));
	ok("game: no exporter, no baseline", events_from_reading(&s, &r, out, 8) == 0 && !s.game_seen);
	r.exporter = true;
	r.game_running = true;
	snprintf(r.game_id, sizeof(r.game_id), "PPSA00001");
	snprintf(r.game_name, sizeof(r.game_name), "First");
	ok("game: the baseline sends nothing", events_from_reading(&s, &r, out, 8) == 0);
	ok("game: the same game sends nothing", events_from_reading(&s, &r, out, 8) == 0);
	readings gone = r;
	gone.exporter = false;
	gone.game_running = false;
	gone.game_id[0] = 0;
	ok("game: the exporter missing is not a stop", events_from_reading(&s, &gone, out, 8) == 0 &&
	                                                    strcmp(s.game_id, "PPSA00001") == 0);
	snprintf(r.game_id, sizeof(r.game_id), "PPSA00002");
	snprintf(r.game_name, sizeof(r.game_name), "Second");
	n = events_from_reading(&s, &r, out, 8);
	ok("game: a switch is a stop and a start", n == 2 && strstr(out[0].payload, "\"event_type\":\"stopped\"") &&
	                                                strstr(out[0].payload, "\"game\":\"First\"") &&
	                                                strstr(out[1].payload, "\"event_type\":\"started\"") &&
	                                                strstr(out[1].payload, "\"title_id\":\"PPSA00002\""));
	r.game_running = false;
	n = events_from_reading(&s, &r, out, 8);
	ok("game: quitting is a stop", n == 1 && strstr(out[0].payload, "\"stopped\"") && strstr(out[0].payload, "Second"));

	/* A trophy names the game that runs; without a game, only the trophy set. */
	r.game_running = true;
	snprintf(r.game_id, sizeof(r.game_id), "PPSA00003");
	snprintf(r.game_name, sizeof(r.game_name), "Third");
	events_from_reading(&s, &r, out, 8);
	notification_row during = trophy_row(30, now - 10, "Bronze", "In game");
	n = events_from_notifications(&s, &during, 1, now, out, 8);
	ok("trophy: the running game's title ID and name", n == 1 && strstr(out[0].payload, "\"title_id\":\"PPSA00003\"") &&
	                                                       strstr(out[0].payload, "\"game\":\"Third\""));
	r.game_running = false;
	events_from_reading(&s, &r, out, 8);
	notification_row after = trophy_row(31, now - 5, "Silver", "No game");
	n = events_from_notifications(&s, &after, 1, now, out, 8);
	ok("trophy: no game running, no game fields", n == 1 && strstr(out[0].payload, "title_id") == NULL &&
	                                                  strstr(out[0].payload, "\"game\"") == NULL);

	/* ShadowMountPlus' storage jobs. */
	storage_status st;
	memset(&st, 0, sizeof(st));
	ok("storage: no answer, nothing", events_from_storage(&s, &st, out, 8) == 0 && !s.storage_seen);
	st.have = true;
	st.job_id = 3;
	snprintf(st.state, sizeof(st.state), "completed");
	ok("storage: a job that ended before the baseline is not sent", events_from_storage(&s, &st, out, 8) == 0);
	st.job_id = 4;
	snprintf(st.state, sizeof(st.state), "transferring");
	ok("storage: a running job sends nothing", events_from_storage(&s, &st, out, 8) == 0);
	snprintf(st.state, sizeof(st.state), "completed");
	snprintf(st.operation, sizeof(st.operation), "copy");
	snprintf(st.destination, sizeof(st.destination), "/mnt/usb0/data/etaHEN/games/PPSA00001 A.ffpfsc");
	n = events_from_storage(&s, &st, out, 8);
	ok("storage: a finished copy", n == 1 && strcmp(out[0].object, "storage") == 0 &&
	                                   strstr(out[0].payload, "\"event_type\":\"completed\"") &&
	                                   strstr(out[0].payload, "\"operation\":\"copy\"") &&
	                                   strstr(out[0].payload, "\"destination\":\"/mnt/usb0/data/etaHEN/games/PPSA00001 A.ffpfsc\""));
	ok("storage: sent once", events_from_storage(&s, &st, out, 8) == 0);
	st.job_id = 5;
	snprintf(st.state, sizeof(st.state), "failed");
	snprintf(st.error, sizeof(st.error), "a game is active");
	n = events_from_storage(&s, &st, out, 8);
	ok("storage: a failed job with its error", n == 1 && strstr(out[0].payload, "\"failed\"") &&
	                                               strstr(out[0].payload, "\"error\":\"a game is active\""));
	event_state fresh;
	events_init(&fresh);
	st.job_id = 7;
	snprintf(st.state, sizeof(st.state), "transferring");
	events_from_storage(&fresh, &st, out, 8);
	snprintf(st.state, sizeof(st.state), "cancelled");
	ok("storage: a job running at the baseline is sent when it ends", events_from_storage(&fresh, &st, out, 8) == 1);

	const char* answer =
		"{\"status\":0,\"job_id\":2,\"operation\":\"copy\",\"state\":\"completed\",\"active\":false,"
		"\"title_id\":\"PPSA02225\",\"destination\":\"\\/mnt\\/usb0\\/data\\/etaHEN\\/games\\/PPSA02225 GOT.ffpfsc\","
		"\"progress_percent\":100.0,\"result_status\":0,\"result_error\":\"\"}";
	sources_parse_storage(answer, &st);
	ok("storage: ShadowMountPlus' answer, fractions and escaped slashes",
	   st.have && st.job_id == 2 && strcmp(st.state, "completed") == 0 && strcmp(st.operation, "copy") == 0 &&
	       strcmp(st.title_id, "PPSA02225") == 0 &&
	       strcmp(st.destination, "/mnt/usb0/data/etaHEN/games/PPSA02225 GOT.ffpfsc") == 0 && st.error[0] == 0);
	sources_parse_storage("{\"status\":2,\"error\":\"storage job not found\"}", &st);
	ok("storage: no job yet", !st.have);
	sources_parse_storage("not json", &st);
	ok("storage: garbage", !st.have);
}

/* --------------------------------------------------------- notifications */

#define TEST_DB "build/notification-test.db"

/* The schema of the system's notification2.db (decision log D9); the rows are made up. */
static void db_exec(const char* sql)
{
	sqlite3* db;
	sqlite3_open(TEST_DB, &db);
	sqlite3_exec(db, sql, NULL, NULL, NULL);
	sqlite3_close(db);
}

static void test_notifications(void)
{
	remove(TEST_DB);
	db_exec("CREATE TABLE notification(    id INTEGER PRIMARY KEY AUTOINCREMENT,    user_id INTEGER DEFAULT -1,"
	        "    originator INTEGER NOT NULL,    is_popped_up INTEGER DEFAULT 0,    server_sync_state INTEGER,"
	        "    notification_id TEXT,    local_notification_id TEXT,    bundle_name TEXT,    state TEXT NOT NULL,"
	        "    created_date_time INTEGER NOT NULL,    updated_date_time INTEGER NOT NULL,"
	        "    expiration_date_time INTEGER,    raw_data TEXT NOT NULL,    upload_data TEXT,    cached_data TEXT,"
	        "    extra_data TEXT );"
	        "INSERT INTO notification(id, originator, bundle_name, state, created_date_time, updated_date_time, raw_data)"
	        " VALUES (20, 0, 'local:Trophy', 'New', 1000, 1000,"
	        " '{\"channelType\":\"Trophies\",\"useCaseId\":\"NUC55\",\"telemetryData\":{\"parameters\":"
	        "{\"isTrophyAttained\":true,\"trophyGrade\":\"Silver\",\"trophyId\":\"3\",\"trophyName\":\"Made up\","
	        "\"trophyNpCommId\":\"NPWR00001_00\"}},\"viewData\":{\"message\":{\"body\":\" Made up\"}}}'),"
	        " (21, 0, NULL, 'New', 2000, 2000,"
	        " '{\"channelType\":\"Downloads\",\"useCaseId\":\"NUC240\",\"viewData\":{\"icon\":{\"parameters\":"
	        "{\"npTitleIds\":[\"PPSA00009_00\"]},\"type\":\"TitleByTitle\"},\"message\":{\"body\":\"Installed.\"}}}'),"
	        " (22, 0, NULL, 'New', 3000, 3000, 'not json'),"
	        " (23, 0, NULL, 'New', 4000, 4000,"
	        " '{\"channelType\":\"Downloads\",\"useCaseId\":\"IDC\",\"viewData\":{\"message\":{\"body\":\"etaHEN\"}}}');");

	notifications_reader reader;
	notifications_init(&reader, TEST_DB);
	static notification_row rows[NOTIFICATIONS_MAX_ROWS];
	int count = 0;
	char error[128];
	notifications_result result = notifications_poll(&reader, 0, 0, rows, &count, error, sizeof(error));
	ok("notifications: read from a copy", result == NOTIFICATIONS_READ);
	ok("notifications: valid rows, oldest first, bad JSON skipped",
	   count == 3 && rows[0].id == 20 && rows[1].id == 21 && rows[2].id == 23);
	ok("notifications: the trophy's fields", strcmp(rows[0].channel, "Trophies") == 0 && strcmp(rows[0].grade, "Silver") == 0 &&
	                                             strcmp(rows[0].trophy_name, "Made up") == 0 &&
	                                             strcmp(rows[0].trophy_id, "3") == 0 &&
	                                             strcmp(rows[0].np_comm_id, "NPWR00001_00") == 0);
	ok("notifications: the title ID without _00, and the message",
	   strcmp(rows[1].title_id, "PPSA00009") == 0 && strcmp(rows[1].message, "Installed.") == 0 && rows[1].updated_ms == 2000);
	ok("notifications: an unchanged file is not read again",
	   notifications_poll(&reader, 23, 4000, rows, &count, error, sizeof(error)) == NOTIFICATIONS_UNCHANGED);

	usleep(20000); /* a later modification time */
	db_exec("INSERT INTO notification(id, originator, state, created_date_time, updated_date_time, raw_data)"
	        " VALUES (24, 0, 'New', 5000, 5000, '{\"channelType\":\"Trophies\",\"telemetryData\":"
	        "{\"parameters\":{\"trophyGrade\":\"Platinum\"}}}');");
	result = notifications_poll(&reader, 23, 4000, rows, &count, error, sizeof(error));
	ok("notifications: only the new row after a change", result == NOTIFICATIONS_READ && count == 1 && rows[0].id == 24 &&
	                                                         strcmp(rows[0].grade, "Platinum") == 0);

	FILE* f = fopen(TEST_DB, "w");
	if (f) {
		fputs("this is not a database", f);
		fclose(f);
	}
	result = notifications_poll(&reader, 24, 5000, rows, &count, error, sizeof(error));
	ok("notifications: a file that is not SQLite is an error", result == NOTIFICATIONS_ERROR && error[0] != 0);
	ok("notifications: and is not tried again until it changes",
	   notifications_poll(&reader, 24, 5000, rows, &count, error, sizeof(error)) == NOTIFICATIONS_UNCHANGED);
	remove(TEST_DB);
	notifications_init(&reader, TEST_DB);
	ok("notifications: a missing file is an error",
	   notifications_poll(&reader, 0, 0, rows, &count, error, sizeof(error)) == NOTIFICATIONS_ERROR);
}

/* ------------------------------------------------------- boot chain */

static void test_chain(void)
{
	char key[32];
	chain_key("shadowmountplus_1.7beta5.elf", key, sizeof(key));
	ok("chain: key cut at '_'", strcmp(key, "shadowmountplus") == 0);
	chain_key("/data/x/etaHEN-13.60.elf", key, sizeof(key));
	ok("chain: key cut at '-' and a digit, lower case", strcmp(key, "etahen") == 0);
	chain_key("websrv-v0.34.elf", key, sizeof(key));
	ok("chain: key cut at '-v' and a digit", strcmp(key, "websrv") == 0);
	chain_key("ps5-exporter.elf", key, sizeof(key));
	ok("chain: a '-' between words stays", strcmp(key, "ps5-exporter") == 0);

	/* Marice's chain and process names on 23 October 2026 (decision log D14). */
	const char* list = "nanodns.elf\n!1500\netaHEN-13.60.elf\n!12500\r\nshadowmountplus_1.7beta5.elf # mounts\n!2000\n"
	                   "ps5-exporter.elf\n!1500\nps5-export-bridge.elf\n@sync\n# ps5-medic-old.elf\n\n"
	                   "/data/elsewhere/ps5-medic.elf\nps5-exporter.elf\n";
	chain_payload chain[CHAIN_MAX];
	int count = chain_parse(list, strlen(list), "/data/ps5_autoloader", chain, CHAIN_MAX);
	ok("chain: six payloads; sleeps, directives, comments and a repeat skipped", count == 6);
	ok("chain: relative and absolute paths", strcmp(chain[0].path, "/data/ps5_autoloader/nanodns.elf") == 0 &&
	                                             strcmp(chain[5].path, "/data/elsewhere/ps5-medic.elf") == 0);
	ok("chain: a comment after a name", strcmp(chain[2].key, "shadowmountplus") == 0 &&
	                                        strcmp(chain[2].name, "shadowmountplus_1.7beta5") == 0);
	ok("chain: object ids", strcmp(chain[3].object, "payload_ps5_exporter") == 0);
	ok("chain: no start for etaHEN or itself", !chain[1].can_start && !chain[4].can_start && chain[0].can_start &&
	                                               chain[2].can_start && chain[3].can_start && chain[5].can_start);
	static const char processes[][20] = { "kernel",           "elfldr.elf",       "etaHEN Critical ser", "nanodns.elf",
	                                      "shadowmountplus.elf", "ps5-exporter.elf", "ps5-export-bridge.e", "eboot.bin" };
	const int n = (int)(sizeof(processes) / sizeof(processes[0]));
	int all = 1;
	for (int i = 0; i < 5; i++) all &= chain_running(&chain[i], processes, n) == 1;
	ok("chain: each running payload found by its process", all);
	ok("chain: ps5-medic not running", chain_running(&chain[5], processes, n) == 0);
	ok("chain: no process table is unknown", chain_running(&chain[0], processes, 0) == -1);
	static const char lookalike[][20] = { "nanodnsx.elf", "ps5-exporter-dev" };
	ok("chain: a longer name is another payload", chain_running(&chain[0], lookalike, 2) == 0);
	ok("chain: a '-' suffix still belongs", chain_running(&chain[3], lookalike, 2) == 1);

	readings r;
	memset(&r, 0, sizeof(r));
	static char storage[24 * 1024];
	char topic[192];
	Buf b;
	buf_init(&b, storage, sizeof(storage));
	ok("discovery: a payload's status sensor",
	   discovery_payload_message(&chain[2], DISCOVERY_PAYLOAD_STATUS, "aabbccddeeff", &r, "0.1.0", topic, sizeof(topic), &b) &&
	       strcmp(topic, "homeassistant/binary_sensor/ps5_aabbccddeeff/payload_shadowmountplus/config") == 0 &&
	       strstr(storage, "\"value_template\":\"{{ value_json.payload_shadowmountplus }}\"") && valid_json(storage));
	buf_init(&b, storage, sizeof(storage));
	ok("discovery: a payload's start button",
	   discovery_payload_message(&chain[2], DISCOVERY_PAYLOAD_START, "aabbccddeeff", &r, "0.1.0", topic, sizeof(topic), &b) &&
	       strcmp(topic, "homeassistant/button/ps5_aabbccddeeff/start_payload_shadowmountplus/config") == 0 &&
	       strstr(storage, "\"command_topic\":\"ps5/aabbccddeeff/command/start/payload_shadowmountplus\"") &&
	       strstr(storage, "\"name\":\"Start shadowmountplus_1.7beta5\"") && valid_json(storage));
	buf_init(&b, storage, sizeof(storage));
	ok("discovery: no start button for etaHEN",
	   !discovery_payload_message(&chain[1], DISCOVERY_PAYLOAD_START, "aabbccddeeff", &r, "0.1.0", topic, sizeof(topic), &b));
	int running[3] = { 1, 0, -1 };
	buf_init(&b, storage, sizeof(storage));
	discovery_payload_state(chain, running, 3, &b);
	ok("state: payloads true, false and unknown",
	   strcmp(storage, "{\"payload_nanodns\":true,\"payload_etahen\":false,\"payload_shadowmountplus\":null}") == 0);

	/* The game list, as ShadowMountPlus answers (shortened; fractions and escapes as it sends them). */
	const char* answer =
		"{\"status\":0,\"games\":[{\"title_id\":\"PPSA17221\",\"title_name\":\"Minecraft\",\"size\":0.5},"
		"{\"title_id\":\"PPSA21904\",\"title_name\":\"\\u5f9e\\u524d\"},{\"title_id\":\"PPSA02225\",\"title_name\":\"Ghost of \\\"T\\\"\"},"
		"{\"title_id\":\"PPSA99000\"},{\"title_name\":\"no id\"}]}";
	game_entry games[GAMES_MAX];
	int games_count = sources_parse_games(answer, games, GAMES_MAX);
	ok("games: titles with an id, sorted by name", games_count == 4 && strcmp(games[0].title_id, "PPSA02225") == 0 &&
	                                                   strcmp(games[1].title_id, "PPSA17221") == 0);
	ok("games: a missing name is the id; escapes decoded",
	   strcmp(games[2].name, "PPSA99000") == 0 && strcmp(games[0].name, "Ghost of \"T\"") == 0 &&
	       strcmp(games[3].name, "\xe5\xbe\x9e\xe5\x89\x8d") == 0);
	ok("games: an error answer is no list", sources_parse_games("{\"status\":2,\"error\":\"x\"}", games, GAMES_MAX) == -1);
	ok("games: garbage is no list", sources_parse_games("<html>", games, GAMES_MAX) == -1);
	ok("games: an empty list", sources_parse_games("{\"status\":0,\"games\":[]}", games, GAMES_MAX) == 0);
	games_count = sources_parse_games(answer, games, GAMES_MAX);
	buf_init(&b, storage, sizeof(storage));
	ok("discovery: the game select", discovery_games_message(games, games_count, "aabbccddeeff", &r, "0.1.0", topic, sizeof(topic), &b) &&
	                                     strcmp(topic, "homeassistant/select/ps5_aabbccddeeff/game_select/config") == 0 &&
	                                     strstr(storage, "\"Ghost of \\\"T\\\" (PPSA02225)\"") &&
	                                     strstr(storage, "\"Minecraft (PPSA17221)\"") && valid_json(storage));
	buf_init(&b, storage, sizeof(storage));
	ok("discovery: no titles removes the select",
	   discovery_games_message(games, 0, "aabbccddeeff", &r, "0.1.0", topic, sizeof(topic), &b) && storage[0] == 0);
	char id[16];
	ok("games: the title ID from an option", discovery_game_from_option("Ghost (of) Tsushima (PPSA02225)", id, sizeof(id)) &&
	                                             strcmp(id, "PPSA02225") == 0);
	ok("games: an option without one", !discovery_game_from_option("Minecraft", id, sizeof(id)) &&
	                                       !discovery_game_from_option("x (ppsa1)", id, sizeof(id)));

	command c = cmd("ps5/aabbccddeeff/command/game_select", "Minecraft (PPSA17221)");
	ok("command: select a game", c.kind == COMMAND_SELECT_GAME && strcmp(c.text, "PPSA17221") == 0);
	ok("command: start the game", cmd("ps5/aabbccddeeff/command/start_game", "PRESS").kind == COMMAND_START_GAME);
	c = cmd("ps5/aabbccddeeff/command/start/payload_ps5_medic", "PRESS");
	ok("command: start a payload", c.kind == COMMAND_START_PAYLOAD && strcmp(c.text, "payload_ps5_medic") == 0);
	ok("command: a payload object with odd characters", cmd("ps5/aabbccddeeff/command/start/../x", "PRESS").kind == COMMAND_NONE);
	ok("command: a start needs PRESS", cmd("ps5/aabbccddeeff/command/start/payload_x", "go").kind == COMMAND_NONE);
}

/* -------------------------------------------------------------- trophies */

static void put32(unsigned char* p, unsigned v)
{
	p[0] = (unsigned char)(v >> 24), p[1] = (unsigned char)(v >> 16), p[2] = (unsigned char)(v >> 8), p[3] = (unsigned char)v;
}

static void test_trophies(void)
{
	/* A made-up T2PD: header, then two blocks of 0x400 data bytes, each followed by 32 hash bytes (left zero). The
	   records lie in the data stream; the second block's records only line up when the hashes are skipped. */
	enum { STREAM = 0x40 + 2 * 0x400, FILE_LEN = 0x40 + 2 * 0x420 };
	static unsigned char stream[STREAM], file[FILE_LEN];
	memset(stream, 0, sizeof(stream));
	memcpy(stream, "T2PD", 4);
	/* grades: id 0 platinum, 1 gold, 2 bronze, 3 bronze */
	const unsigned grades[4] = { 1, 2, 4, 4 };
	size_t at = 0x1c0;
	for (unsigned id = 0; id < 4; id++, at += 0xc0) {
		put32(stream + at, 0x500), put32(stream + at + 4, 0xc0), put32(stream + at + 0x10, id), put32(stream + at + 0x14, grades[id]);
	}
	/* id 3's grade record (0x400-0x4c0) straddles the first block's end at 0x440. States: id 2 and 1 earned (1
	   later), 3 not. */
	const unsigned long long t1 = (1800000000ULL + 62135596800ULL) * 1000000ULL, t2 = t1 + 60000000ULL;
	const struct {
		unsigned id, flags;
		unsigned long long when;
	} states[] = { { 2, 0x11, t1 }, { 3, 0x10, 0 }, { 1, 0x01, t2 }, { 0, 0, 0 } }; /* 0x01: an older file */
	at = 0x4c0;
	for (size_t i = 0; i < 4; i++, at += 0x50) {
		put32(stream + at, 0x800), put32(stream + at + 4, 0x50), put32(stream + at + 0x10, states[i].id), put32(stream + at + 0x14, states[i].flags);
		put32(stream + at + 0x20, (unsigned)(states[i].when >> 32)), put32(stream + at + 0x24, (unsigned)states[i].when);
	}
	memcpy(file, stream, 0x40);
	memcpy(file + 0x40, stream + 0x40, 0x400);
	memcpy(file + 0x40 + 0x420, stream + 0x440, 0x400);
	trophy_summary s;
	ok("trophies: counted by grade", trophies_summary(file, sizeof(file), &s) && s.total == 4 && s.grade[1] == 1 &&
	                                     s.grade[2] == 1 && s.grade[4] == 2);
	ok("trophies: earned ones (0x11 and the older 0x01), the newest last", s.earned == 2 && s.earned_grade[2] == 1 && s.earned_grade[4] == 1 &&
	                                                 s.last_id == 1 && s.last_unix == 1800000060LL);
	/* points: 180 + 90 + 15 + 15 = 300, earned 90 + 15 = 105 */
	ok("trophies: progress by points", s.progress == 35);
	ok("trophies: not a T2PD file", !trophies_summary(stream, 100, &s) && !trophies_summary(file, sizeof(file) - 1, &s));
	char set[16];
	const unsigned char npbind[] = "\x00\x01junk NPWR4967_00 NPWR49679_00\x00tail";
	ok("trophies: the set from npbind.dat", trophies_set_from_npbind(npbind, sizeof(npbind), set, sizeof(set)) &&
	                                            strcmp(set, "NPWR49679_00") == 0);
	ok("trophies: no set in npbind.dat", !trophies_set_from_npbind((const unsigned char*)"nothing", 7, set, sizeof(set)));
	static char text[1024];
	Buf b;
	buf_init(&b, text, sizeof(text));
	{
		trophy_game tg;
		memset(&tg, 0, sizeof(tg));
		trophies_summary(file, sizeof(file), &tg.s);
		snprintf(tg.set, sizeof(tg.set), "NPWR49679_00");
		snprintf(tg.name, sizeof(tg.name), "Days Gone");
		snprintf(tg.last_trophy, sizeof(tg.last_trophy), "Gold one");
		snprintf(tg.last_detail, sizeof(tg.last_detail), "Do \"it\"");
		discovery_game_trophies(&tg, false, &b);
	}
	ok("trophies: the state message", strstr(text, "\"progress\":35,\"earned\":2,\"trophies\":4") &&
	                                      strstr(text, "\"earned_bronze\":1,\"bronze\":2") &&
	                                      strstr(text, "\"game\":\"Days Gone\",\"running\":false") &&
	                                      strstr(text, "\"last_trophy\":\"Gold one\",\"last_description\":\"Do \\\"it\\\"\",\"last_grade\":\"gold\"") &&
	                                      strstr(text, "\"last_earned\":\"2027-01-15T08:01:00Z\""));
	buf_init(&b, text, sizeof(text));
	discovery_game_trophies(NULL, false, &b);
	ok("trophies: none is a null progress", strcmp(text, "{\"progress\":null}") == 0);

	const char meta[] = "{\"schemaVersion\":\"0.90\",\"metadata\":{\"titleMetadata\":{\"name\":\"EA SPORTS\\u2122 \\\"UFC\\\" 6\"},"
	                    "\"trophyMetadata\":[{\"id\":\"0000\",\"name\":\"Hall of Fame\",\"detail\":\"x\"},"
	                    "{\"id\":\"0006\",\"name\":\"Willkommen bei UFC 6\",\"detail\":\"y\"}]}}";
	char name[96];
	ok("trophies: the game's name, escapes decoded", trophies_meta_title(meta, strlen(meta), name, sizeof(name)) &&
	                                                     strcmp(name, "EA SPORTS\xE2\x84\xA2 \"UFC\" 6") == 0);
	char detail[64];
	ok("trophies: a trophy's name and detail by id", trophies_meta_trophy(meta, strlen(meta), 6, name, sizeof(name), detail, sizeof(detail)) &&
	                                                 strcmp(detail, "y") == 0 &&
	                                          strcmp(name, "Willkommen bei UFC 6") == 0);
	ok("trophies: a missing name", !trophies_meta_trophy(meta, strlen(meta), 7, name, sizeof(name), NULL, 0) &&
	                                   !trophies_meta_title("{}", 2, name, sizeof(name)));
	trophy_game g;
	memset(&g, 0, sizeof(g));
	snprintf(g.set, sizeof(g.set), "NPWR46385_00");
	snprintf(g.name, sizeof(g.name), "A \"quoted\" game");
	snprintf(g.last_trophy, sizeof(g.last_trophy), "Hall of Fame");
	trophies_summary(file, sizeof(file), &g.s);
	g.changed = 1800000000LL;
	buf_init(&b, text, sizeof(text));
	discovery_trophy_game(&g, false, &b);
	ok("trophy games: short for Home Assistant", strstr(text, "\"name\":\"A \\\"quoted\\\" game\",\"platform\":\"PS5\",\"entity\":\"image.ps5_game_npwr46385_00\",\"progress\":35,\"earned\":2,\"trophies\":4,\"platinum_earned\":false") &&
	                                                 strstr(text, "\"last_trophy\":\"Hall of Fame\"") &&
	                                                 strstr(text, "\"set\":\"NPWR46385_00\"") && !strstr(text, "played_hours") &&
	                                                 !strstr(text, "\"changed\""));
	buf_init(&b, text, sizeof(text));
	discovery_trophy_game(&g, true, &b);
	snprintf(g.last_trophy_en, sizeof(g.last_trophy_en), "Hall of Fame EN");
	buf_init(&b, text, sizeof(text));
	discovery_trophy_game(&g, true, &b);
	ok("trophy games: the web page's list has the English name and the trophy id",
	   strstr(text, "\"last_trophy_en\":\"Hall of Fame EN\"") && strstr(text, "\"last_id\":"));
	buf_init(&b, text, sizeof(text));
	discovery_trophy_game(&g, false, &b);
	ok("trophy games: Home Assistant's list stays short", !strstr(text, "last_trophy_en") && !strstr(text, "last_id"));
	g.last_trophy_en[0] = 0;
	trophy_earned earned[4];
	ok("trophies: earned ones, newest first", trophies_earned(file, sizeof(file), earned, 4) == 2 && earned[0].id == 1 &&
	                                              earned[0].when == 1800000060LL && earned[1].id == 2 && earned[1].grade == 4);
	{
		/* Every trophy of the set, by id, with the two earned ones marked; then as the local API writes it. */
		trophy_entry all[8];
		const int n = trophies_all(file, sizeof(file), all, 8);
		int got = 0;
		for (int i = 0; i < n; i++) got += all[i].earned;
		ok("trophies: the whole set by id", n == 4 && got == 2 && all[0].id < all[1].id && all[1].id == 1 && all[1].earned &&
		                                        all[1].when == 1800000060LL && !all[0].earned && all[0].when == 0);
		ok("trophies: not a T2PD file lists nothing", trophies_all(file, 100, all, 8) == 0);
		trophy_game listed;
		memset(&listed, 0, sizeof(listed));
		snprintf(listed.set, sizeof(listed.set), "NPWR00001_00");
		snprintf(listed.title_id, sizeof(listed.title_id), "CUSA00001");
		const char meta[] = "{\"metadata\":{\"trophyMetadata\":[{\"id\":\"0001\",\"name\":\"First \\\"one\\\"\",\"detail\":\"Do it\"}]}}";
		static char json[2048];
		Buf lb;
		buf_init(&lb, json, sizeof(json));
		discovery_trophy_list(&listed, all, n, meta, strlen(meta), NULL, 0, &lb);
		ok("trophy list: set, platform from the title ID, state and names",
		   strstr(json, "{\"set\":\"NPWR00001_00\",\"title_id\":\"CUSA00001\",\"platform\":\"PS4\",\"trophies\":[") &&
		       strstr(json, "\"id\":1,") && strstr(json, "\"earned\":true,\"earned_at\":\"2027-01-15T08:01:00Z\"") &&
		       strstr(json, "\"name\":\"First \\\"one\\\"\",\"description\":\"Do it\"") && !strstr(json, "name_en") &&
		       json[strlen(json) - 2] == ']');
		listed.title_id[0] = 0;
		buf_init(&lb, json, sizeof(json));
		discovery_trophy_list(&listed, all, n, NULL, 0, NULL, 0, &lb);
		ok("platform: a set without a title ID is a PS5 set", strstr(json, "{\"set\":\"NPWR00001_00\",\"platform\":\"PS5\",") != NULL);
		ok("platform: by the title ID's prefix", strcmp(discovery_platform("PPSA38500"), "PS5") == 0 &&
		                                             strcmp(discovery_platform("CUSA00001"), "PS4") == 0 && discovery_platform("")[0] == 0);
	}
	readings none;
	memset(&none, 0, sizeof(none));
	char topic[192];
	static char entity[2048];
	buf_init(&b, entity, sizeof(entity));
	ok("games: an image entity that stays while the console is off",
	   discovery_game_entity(&g, "aabbccddeeff", &none, "0.1.0", topic, sizeof(topic), &b) && valid_json(entity) &&
	       strcmp(topic, "homeassistant/image/ps5_aabbccddeeff/game_npwr46385_00/config") == 0 &&
	       strstr(entity, "\"default_entity_id\":\"image.ps5_game_npwr46385_00\"") &&
	       strstr(entity, "\"name\":\"Game A \\\"quoted\\\" game\"") &&
	       strstr(entity, "\"image_topic\":\"ps5/aabbccddeeff/game/npwr46385_00/icon\"") &&
	       strstr(entity, "\"json_attributes_topic\":\"ps5/aabbccddeeff/game/npwr46385_00\"") && !strstr(entity, "availability"));
	/* With its title ID and play time the game is keyed by the title. */
	trophy_game played = g;
	snprintf(played.title_id, sizeof(played.title_id), "PPSA38500");
	played.played_s = 8309, played.sessions = 15, played.last_played = 1800000000LL;
	buf_init(&b, text, sizeof(text));
	discovery_trophy_game(&played, false, &b);
	ok("games: title ID and play time", strstr(text, "\"title_id\":\"PPSA38500\",\"platform\":\"PS5\",\"entity\":\"image.ps5_game_ppsa38500\"") &&
	                                        strstr(text, "\"played_hours\":2.3,\"sessions\":15,\"last_played\":\"2027-01-15T08:00:00Z\"") &&
	                                        strstr(text, "\"progress\":35"));
	trophy_game no_trophies;
	memset(&no_trophies, 0, sizeof(no_trophies));
	snprintf(no_trophies.title_id, sizeof(no_trophies.title_id), "PPSA11453");
	snprintf(no_trophies.name, sizeof(no_trophies.name), "BlackBox");
	no_trophies.played_s = 654, no_trophies.sessions = 2;
	buf_init(&b, text, sizeof(text));
	discovery_trophy_game(&no_trophies, true, &b);
	ok("games: a game without trophies has play time only", strstr(text, "\"entity\":\"image.ps5_game_ppsa11453\"") &&
	                                                            !strstr(text, "progress") && !strstr(text, "\"set\""));
	buf_init(&b, entity, sizeof(entity));
	ok("trophy history: slot entities", discovery_history_entity(3, "aabbccddeeff", &none, "0.1.0", topic, sizeof(topic), &b) &&
	                                        valid_json(entity) && strstr(entity, "\"default_entity_id\":\"image.ps5_trophy_history_3\"") &&
	                                        !strstr(entity, "availability"));
	trophy_history_item h;
	memset(&h, 0, sizeof(h));
	snprintf(h.set, sizeof(h.set), "NPWR46385_00");
	snprintf(h.game, sizeof(h.game), "UFC 6");
	snprintf(h.name, sizeof(h.name), "Willkommen");
	snprintf(h.detail, sizeof(h.detail), "Deine \"Reise\"");
	h.id = 6, h.grade = 4, h.when = 1800000000LL;
	buf_init(&b, text, sizeof(text));
	discovery_history_item(&h, &b);
	ok("trophy history: an item", strstr(text, "\"trophy\":\"Willkommen\",\"description\":\"Deine \\\"Reise\\\"\",\"grade\":\"bronze\"") &&
	                                  strstr(text, "\"game_entity\":\"image.ps5_game_npwr46385_00\"") &&
	                                  strstr(text, "\"earned\":\"2027-01-15T08:00:00Z\""));
	buf_init(&b, text, sizeof(text));
	discovery_history_item(NULL, &b);
	ok("trophy history: an empty slot", strcmp(text, "{\"trophy\":null}") == 0);
	buf_init(&b, text, sizeof(text));
	discovery_trophy_game(&g, true, &b);
	ok("trophy games: full for the web page", strstr(text, "\"set\":\"NPWR46385_00\"") && strstr(text, "\"earned_gold\":1,\"gold\":1") &&
	                                              strstr(text, "\"changed\":\"2027-01-15T08:00:00Z\"}"));
}

/* -------------------------------------------------------------- playtime */

static void test_playtime(void)
{
	playtime p;
	playtime_init(&p);
	playtime_tick(&p, "PPSA00001", 5, "2026-12-06"); /* the game starts: the run begins here */
	for (int i = 0; i < 12; i++) playtime_tick(&p, "PPSA00001", 5, "2026-12-06");
	ok("playtime: a run of one minute", p.run_s == 60 && playtime_today(&p, "PPSA00001") == 60);
	playtime_tick(&p, "PPSA00001", 3600, "2026-12-06");
	ok("playtime: a long gap counts as 30 s at most", p.run_s == 90);
	playtime_tick(&p, "", 5, "2026-12-06");
	playtime_tick(&p, "PPSA00001", 5, "2026-12-06");
	playtime_tick(&p, "PPSA00001", 5, "2026-12-06");
	ok("playtime: a new run, today goes on", p.run_s == 5 && playtime_today(&p, "PPSA00001") == 95);
	playtime_tick(&p, "PPSA00002", 5, "2026-12-06");
	ok("playtime: another game has its own run", p.run_s == 0 && playtime_today(&p, "PPSA00002") == 0 &&
	                                                 playtime_today(&p, "PPSA00001") == 95);
	ok("playtime: saved", playtime_save(&p, "build/config/playtime.txt"));
	playtime back;
	playtime_init(&back);
	playtime_load(&back, "build/config/playtime.txt", "2026-12-06");
	ok("playtime: today's totals load again", playtime_today(&back, "PPSA00001") == 95 && back.count == 1);
	playtime_init(&back);
	playtime_load(&back, "build/config/playtime.txt", "2026-12-07");
	ok("playtime: yesterday's file starts at zero", back.count == 0 && strcmp(back.day, "2026-12-07") == 0);
	playtime_tick(&p, "PPSA00002", 5, "2026-12-07");
	ok("playtime: a new day starts at zero, the run goes on", playtime_today(&p, "PPSA00001") == 0 &&
	                                                              playtime_today(&p, "PPSA00002") == 5 && p.run_s == 5);
	remove("build/config/playtime.txt");
	playtime_init(&p);
	playtime_tick(&p, "PPSA00003", 5, "2026-12-07");
	playtime_resume(&p, 1800);
	ok("playtime: a run that began before the payload", p.run_s == 1800 && playtime_today(&p, "PPSA00003") == 1800);
	playtime_resume(&p, 60);
	ok("playtime: an earlier start never shortens it", p.run_s == 1800);

	static playtotals t, again;
	memset(&t, 0, sizeof(t));
	playtotals_run(&t, "PPSA00001", 1000, 60, 1060);
	playtotals_run(&t, "PPSA00001", 1000, 120, 1120);
	ok("playtotals: one run counts what is new", t.count == 1 && t.t[0].s == 120 && t.t[0].sessions == 1 && t.t[0].last == 1120);
	playtotals_run(&t, "PPSA00001", 1000, 90, 1130); /* the payload restarted and counts the same run again from less */
	playtotals_run(&t, "PPSA00001", 1000, 180, 1180);
	ok("playtotals: a payload restart neither counts twice nor adds a session", t.t[0].s == 180 && t.t[0].sessions == 1);
	playtotals_run(&t, "PPSA00001", 5000, 30, 5030);
	ok("playtotals: a new process is a new session", t.t[0].s == 210 && t.t[0].sessions == 2);
	playtotals_add(&t, "PPSA00002", 3600, 4, 900);
	ok("playtotals: sessions from the log", t.count == 2 && t.t[1].s == 3600 && t.t[1].sessions == 4);
	ok("playtotals: saved", playtotals_save(&t, "build/config/playtotals.txt"));
	ok("playtotals: loaded", playtotals_load(&again, "build/config/playtotals.txt") && again.count == 2 &&
	                             again.t[0].s == 210 && again.t[0].run_start == 5000 && again.t[0].run_counted == 30);
	remove("build/config/playtotals.txt");
	ok("playtotals: a missing file says so", !playtotals_load(&again, "build/config/playtotals.txt") && again.count == 0);

	/* The console's log: a game and a system dialog of this user, a game of another user. */
	sqlite3* db = NULL;
	remove("build/config/sl2_log.db");
	sqlite3_open("build/config/sl2_log.db", &db);
	sqlite3_exec(db,
	             "CREATE TABLE tbl_log (event_id TEXT, created_date TEXT, log TEXT, user_id0 INTEGER);"
	             "INSERT INTO tbl_log VALUES ('ApplicationSessionEnd', '2026-12-06T02:10:47.89Z',"
	             " '{\"appTitleId\":\"PPSA00009\",\"appCategoryType\":\"ps5_native_game\",\"totalFgTime\":2150}', 7),"
	             " ('ApplicationSessionEnd', '2026-12-05T02:10:47.89Z',"
	             " '{\"appTitleId\":\"PPSA00009\",\"appCategoryType\":\"ps5_native_game\",\"totalFgTime\":50}', 7),"
	             " ('ApplicationSessionEnd', '2026-12-06T02:10:58.12Z',"
	             " '{\"appTitleId\":\"NPXS40093\",\"appCategoryType\":\"ps5_common_dialog\",\"totalFgTime\":9}', 7),"
	             " ('ApplicationSessionEnd', '2026-12-06T02:10:58.12Z',"
	             " '{\"appTitleId\":\"PPSA00008\",\"appCategoryType\":\"ps5_native_game\",\"totalFgTime\":99}', 8),"
	             " ('ApplicationSessionStart', '2026-12-06T02:00:00.00Z', '{\"appTitleId\":\"PPSA00009\"}', 7);",
	             NULL, NULL, NULL);
	sqlite3_close(db);
	memset(&t, 0, sizeof(t));
	ok("playtotals: the log gives this user's games", playtotals_seed(&t, "build/config/sl2_log.db", 7) == 1 && t.count == 1 &&
	                                                      t.t[0].s == 2200 && t.t[0].sessions == 2 && t.t[0].last == 1796523047);
	remove("build/config/sl2_log.db");
	ok("playtotals: no log, -1", playtotals_seed(&t, "build/config/missing.db", 7) == -1);

	/* The totals lost all but today's half hour; the log still has the weeks before. */
	static playtotals lost, log_has;
	memset(&lost, 0, sizeof(lost));
	memset(&log_has, 0, sizeof(log_has));
	playtotals_add(&lost, "PPSA00001", 1800, 1, 5000);
	playtotals_add(&lost, "PPSA00003", 7200, 2, 4000);
	playtotals_add(&log_has, "PPSA00001", 50000, 16, 4500);
	playtotals_add(&log_has, "PPSA00002", 3600, 4, 900);
	playtotals_add(&log_has, "PPSA00003", 3600, 1, 3000);
	ok("playtotals: the log gives back what the totals lost, and never takes", playtotals_heal(&lost, &log_has) == 2 && lost.count == 3 &&
	       lost.t[0].s == 50000 && lost.t[0].sessions == 16 && lost.t[0].last == 5000 && lost.t[1].s == 7200 && lost.t[1].sessions == 2 &&
	       strcmp(lost.t[2].id, "PPSA00002") == 0 && lost.t[2].s == 3600 && playtotals_heal(&lost, &log_has) == 0);

	/* An app's name: the language block, not the same text as the value of defaultLanguage. */
	char title[96];
	ok("app title: English over the languages listed before it",
	   trophies_app_title("{\"localizedParameters\": {\r\n  \"ar-AE\": {\"titleName\": \"AR\"},\r\n  \"defaultLanguage\": \"en-US\",\r\n"
	                      "  \"el-GR\": {\"titleName\": \"GR\"},\r\n  \"en-US\": {\r\n \"titleName\": \"Marvel's \\\"W\\\"\"}}}",
	                      title, sizeof(title)) && strcmp(title, "Marvel's \"W\"") == 0);
	ok("app title: German first", trophies_app_title("{\"de-DE\": {\"titleName\": \"Deutsch\"}, \"en-US\": {\"titleName\": \"English\"}}",
	                                                 title, sizeof(title)) && strcmp(title, "Deutsch") == 0);
	ok("app title: else the first", trophies_app_title("{\"defaultLanguage\": \"ja-JP\", \"ja-JP\": {\"titleName\": \"JP\"}}", title, sizeof(title)) &&
	                                    strcmp(title, "JP") == 0);
	ok("app title: none", !trophies_app_title("{}", title, sizeof(title)));
}

/* ------------------------------------------------------------------- art */

/* In stb_image_write's implementation (stb.o), not in its header. */
unsigned char* stbi_write_png_to_mem(const unsigned char* pixels, ptrdiff_t stride_bytes, int x, int y, int n, int* out_len);

static void test_art(void)
{
	/* A 960x540 picture as PNG, as the system keeps a game's art (smaller here, the same shape). */
	enum { W = 960, H = 540 };
	static unsigned char pixels[W * H * 3];
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			unsigned char* p = &pixels[(y * W + x) * 3];
			p[0] = (unsigned char)(x * 255 / W);
			p[1] = (unsigned char)(y * 255 / H);
			p[2] = (unsigned char)((x ^ y) & 0xff);
		}
	int png_len = 0;
	unsigned char* png = stbi_write_png_to_mem(pixels, W * 3, W, H, 3, &png_len);
	static unsigned char jpeg[60 * 1024];
	size_t size = png ? art_jpeg(png, (size_t)png_len, jpeg, sizeof(jpeg)) : 0;
	ok("art: a JPEG that fits one MQTT message", size > 1000 && size <= sizeof(jpeg) && jpeg[0] == 0xff && jpeg[1] == 0xd8);
	/* The baseline frame header (FF C0) holds the height, then the width. */
	int width = 0, height = 0;
	for (size_t i = 2; i + 9 < size; i++)
		if (jpeg[i] == 0xff && jpeg[i + 1] == 0xc0) {
			height = jpeg[i + 5] << 8 | jpeg[i + 6];
			width = jpeg[i + 7] << 8 | jpeg[i + 8];
			break;
		}
	ok("art: shrunk to 480 wide, aspect kept", width == ART_WIDTH && height == 270);
	ok("art: too small a buffer gives nothing", png && art_jpeg(png, (size_t)png_len, jpeg, 200) == 0);
	free(png);
	ok("art: not a PNG gives nothing", art_jpeg((const unsigned char*)"not a picture", 13, jpeg, sizeof(jpeg)) == 0);
	{
		/* A UCP with two entries, laid out as the console's (art.h). */
		static unsigned char ucp[ART_UCP_HEADER + 2 * ART_UCP_ENTRY];
		memset(ucp, 0, sizeof(ucp));
		memcpy(ucp, "\xb2\x28\xc6\x0a", 4);
		ucp[0x13] = 2;
		unsigned char* e = ucp + ART_UCP_HEADER;
		memcpy(e, "icon0_en-US.png", 15);
		e[39] = 0xa0;
		e += ART_UCP_ENTRY;
		memcpy(e, "trop0006.png", 12);
		e[37] = 0x07, e[38] = 0x5b, e[39] = 0x30;
		e[45] = 0x04, e[46] = 0xd1, e[47] = 0x17;
		unsigned long long off = 0, len = 0;
		ok("ucp: the entry count", art_ucp_count(ucp, sizeof(ucp)) == 2 && art_ucp_count((const unsigned char*)"nope", 4) == -1);
		ok("ucp: a trophy's PNG by name", art_ucp_find(ucp + ART_UCP_HEADER, 2 * ART_UCP_ENTRY, "trop0006.png", &off, &len) &&
		                                      off == 0x75b30 && len == 0x4d117);
		ok("ucp: trophies counted by their pictures", art_ucp_trophies(ucp + ART_UCP_HEADER, 2 * ART_UCP_ENTRY) == 1);
		ok("ucp: the game icon by its prefix", art_ucp_find(ucp + ART_UCP_HEADER, 2 * ART_UCP_ENTRY, "icon0*", &off, &len) &&
		                                           off == 0xa0);
		ok("ucp: a missing name", !art_ucp_find(ucp + ART_UCP_HEADER, 2 * ART_UCP_ENTRY, "trop0007.png", &off, &len) &&
		                              !art_ucp_find(ucp + ART_UCP_HEADER, 2 * ART_UCP_ENTRY, "trop", &off, &len));
	}
	{
		/* A notification's picture: the JPEG made above and the PNG, each as a PNG at most 512 on its longer side. */
		int out_len = 0, png_len2 = 0;
		unsigned char* png2 = stbi_write_png_to_mem(pixels, W * 3, W, H, 3, &png_len2);
		unsigned char* from_png = png2 ? art_png(png2, (size_t)png_len2, 512, false, &out_len) : NULL;
		/* IHDR: width and height, big-endian, at bytes 16 and 20. */
		int pw = from_png ? from_png[16] << 24 | from_png[17] << 16 | from_png[18] << 8 | from_png[19] : 0;
		int ph = from_png ? from_png[20] << 24 | from_png[21] << 16 | from_png[22] << 8 | from_png[23] : 0;
		ok("notify image: a square of 512, the whole picture inside", from_png && memcmp(from_png, "\x89PNG", 4) == 0 &&
		                                                                pw == 512 && ph == 512);
		free(from_png);
		from_png = png2 ? art_png(png2, (size_t)png_len2, 256, true, &out_len) : NULL;
		pw = from_png ? from_png[16] << 24 | from_png[17] << 16 | from_png[18] << 8 | from_png[19] : 0;
		ph = from_png ? from_png[20] << 24 | from_png[21] << 16 | from_png[22] << 8 | from_png[23] : 0;
		ok("notify image: cover gives the middle square", from_png && pw == 256 && ph == 256);
		free(from_png);
		free(png2);
		int len2 = 0;
		size_t jsize = art_placeholder(jpeg, sizeof(jpeg)); /* a JPEG to read back */
		unsigned char* from_jpeg = art_png(jpeg, jsize, 512, false, &len2);
		ok("notify image: a JPEG becomes a PNG", from_jpeg && memcmp(from_jpeg, "\x89PNG", 4) == 0 && len2 > 0);
		free(from_jpeg);
		ok("notify image: not a picture", art_png((const unsigned char*)"nope", 4, 512, false, &len2) == NULL);
	}
	size = art_placeholder(jpeg, sizeof(jpeg));
	ok("art: the placeholder is a small JPEG", size > 100 && size < 8192 && jpeg[0] == 0xff && jpeg[1] == 0xd8);
}

/* Everything a request to Sony carries, as one text. */
static const char* psn_text(const psn_request* r)
{
	static char all[16 * 1024];
	snprintf(all, sizeof(all), "%s\n%s\n%s\n%s\n%s", r->url, r->headers[0], r->headers[1], r->headers[2], r->body);
	return all;
}

/* No request may name the console: these come from the test console's model, firmware, id, addresses and the
   payload's own name. The builders take tokens only, so this holds by construction; the test keeps it so. */
static bool psn_private(const psn_request* r)
{
	static const char* const FORBIDDEN[] = { "CFI-", "ps5", "PS5", "firmware", "13.60", "aabbccddeeff", "192.168.", "aa:bb:cc",
		                                 "User-Agent", "X-", "serial", "duid", "device" };
	const char* text = psn_text(r);
	for (size_t i = 0; i < sizeof(FORBIDDEN) / sizeof(FORBIDDEN[0]); i++)
		if (strstr(text, FORBIDDEN[i])) return false;
	/* Only these header names, and only Sony's two hosts. */
	for (int h = 0; h < PSN_HEADERS; h++)
		if (r->headers[h][0] && strncmp(r->headers[h], "Cookie: npsso=", 14) != 0 &&
		    strncmp(r->headers[h], "Content-Type: application/x-www-form-urlencoded", 47) != 0 &&
		    strncmp(r->headers[h], "Authorization: ", 15) != 0 && strcmp(r->headers[h], "Accept-Language: en-US") != 0)
			return false;
	return strncmp(r->url, "https://ca.account.sony.com/", 28) == 0 || strncmp(r->url, "https://m.np.playstation.com/", 29) == 0;
}

static void test_psn(void)
{
	static psn_request r;
	const char npsso[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab";
	ok("psn: an NPSSO is 64 letters and digits", psn_npsso_valid(npsso) && !psn_npsso_valid("short") && !psn_npsso_valid(NULL) &&
	                                                 !psn_npsso_valid("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ012345678\r\nX"));
	ok("psn: the request for a code", psn_request_code(&r, npsso) && !r.post && r.body[0] == 0 && r.headers[1][0] == 0 &&
	       strcmp(r.url, "https://ca.account.sony.com/api/authz/v3/oauth/authorize?access_type=offline"
	                     "&client_id=09515159-7237-4370-9b40-3806e67c0891&redirect_uri=com.scee.psxandroid.scecompcall%3A%2F%2Fredirect"
	                     "&response_type=code&scope=psn%3Amobile.v2.core%20psn%3Aclientapp") == 0 &&
	       strcmp(r.headers[0], "Cookie: npsso=abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab") == 0);
	bool private = psn_private(&r);
	ok("psn: a bad NPSSO builds no request", !psn_request_code(&r, "not-an-npsso") && r.url[0] == 0);

	char code[128];
	ok("psn: the code from the redirect", psn_code_from_redirect("com.scee.psxandroid.scecompcall://redirect/?code=v3.AbC-1_2&cid=x", code, sizeof(code)) &&
	                                          strcmp(code, "v3.AbC-1_2") == 0);
	ok("psn: a redirect without a code, or with another field ending in code",
	   !psn_code_from_redirect("https://example.invalid/?error=login_required", code, sizeof(code)) &&
	       !psn_code_from_redirect("https://example.invalid/?barcode=1", code, sizeof(code)) && !psn_code_from_redirect(NULL, code, sizeof(code)));

	ok("psn: the code for tokens", psn_request_tokens(&r, "v3.AbC-1_2") && r.post &&
	       strcmp(r.url, "https://ca.account.sony.com/api/authz/v3/oauth/token") == 0 &&
	       strcmp(r.headers[0], "Content-Type: application/x-www-form-urlencoded") == 0 &&
	       strncmp(r.headers[1], "Authorization: Basic MDk1MTUx", 28) == 0 &&
	       strcmp(r.body, "code=v3.AbC-1_2&redirect_uri=com.scee.psxandroid.scecompcall%3A%2F%2Fredirect&grant_type=authorization_code&token_format=jwt") == 0);
	private = private && psn_private(&r);
	ok("psn: a code that could add a field or a header is refused", !psn_request_tokens(&r, "v3&grant_type=x") && !psn_request_tokens(&r, "v3\r\nX: 1") && r.url[0] == 0);
	ok("psn: the refresh token for new tokens", psn_request_refresh(&r, "abc-DEF_123") &&
	       strcmp(r.body, "refresh_token=abc-DEF_123&grant_type=refresh_token&token_format=jwt&scope=psn%3Amobile.v2.core%20psn%3Aclientapp") == 0);
	private = private && psn_private(&r);

	ok("psn: a data request", psn_request_data(&r, "/trophy/v1/users/me/trophyTitles?limit=800", "eyJ.abc.def") && !r.post && r.body[0] == 0 &&
	       strcmp(r.url, "https://m.np.playstation.com/api/trophy/v1/users/me/trophyTitles?limit=800") == 0 &&
	       strcmp(r.headers[0], "Authorization: Bearer eyJ.abc.def") == 0 && strcmp(r.headers[1], "Accept-Language: en-US") == 0 &&
	       r.headers[2][0] == 0);
	private = private && psn_private(&r);
	ok("psn: a path that leaves the server or carries a space is refused", !psn_request_data(&r, "@example.invalid/x", "t") &&
	       !psn_request_data(&r, "/x y", "t") && !psn_request_data(&r, "/x\r\nHost: example.invalid", "t") && !psn_request_data(&r, "/x", "bad token"));
	ok("psn: no request names the console, its address or this payload", private);
	{
		/* The presence of 20 accounts in one request, as read_social asks for it: 19-digit account numbers. */
		char path[480];
		int len = snprintf(path, sizeof(path), "/userProfile/v1/internal/users/basicPresences?type=primary&accountIds=");
		for (int i = 0; i < 20; i++) len += snprintf(path + len, sizeof(path) - (size_t)len, "%s%lld", i ? "," : "", 1234567890123456789LL + i);
		ok("psn: a presence request for 20 accounts fits", (size_t)len < sizeof(path) && psn_request_data(&r, path, "eyJ.abc.def") &&
		                                                      strlen(r.url) == 32 + (size_t)len && strstr(r.url, ",1234567890123456808") != NULL);
		char longer[600];
		memset(longer, 'a', sizeof(longer) - 1);
		longer[0] = '/', longer[sizeof(longer) - 1] = 0;
		ok("psn: a path the address has no room for is refused", !psn_request_data(&r, longer, "eyJ.abc.def"));
	}

	static psn_tokens t;
	const char answer[] = "{\"access_token\":\"eyJ.abc.def\",\"token_type\":\"bearer\",\"expires_in\":3599,\"scope\":\"psn:mobile.v2.core psn:clientapp\","
	                      "\"id_token\":\"eyJ.x.y\",\"refresh_token\":\"abc-DEF_123\",\"refresh_token_expires_in\":5183999}";
	ok("psn: tokens from the answer", psn_tokens_from_json(answer, strlen(answer), &t) && strcmp(t.access, "eyJ.abc.def") == 0 &&
	                                      strcmp(t.refresh, "abc-DEF_123") == 0 && t.access_for == 3599 && t.refresh_for == 5183999);
	const char refused[] = "{\"error\":\"invalid_grant\",\"error_description\":\"Invalid refresh token\",\"error_code\":4159}";
	ok("psn: an error answer has no tokens", !psn_tokens_from_json(refused, strlen(refused), &t) && t.access[0] == 0 &&
	                                             !psn_tokens_from_json("<html>", 6, &t));
	ok("psn: a number by its key", psn_number("{\"trophyTitles\":[],\"totalItemCount\":56}", "totalItemCount", -1) == 56 &&
	                                   psn_number("{\"a\": 7}", "a", -1) == 7 && psn_number("{}", "a", -1) == -1 && psn_number(NULL, "a", -1) == -1);
}

static void test_media(void)
{
	ok("media: paths below photo and video with a picture or video ending",
	   media_path_ok("photo/NPXS40087/PPSA38500/1f5/20261206_044343_00969866.jpg") && media_path_ok("video/NPXS40087/PPSA08330/387/a.webm") &&
	       media_path_ok("video/x/b.MP4"));
	ok("media: nothing outside, nothing else", !media_path_ok("photo/../config.json") && !media_path_ok("/photo/a.jpg") &&
	                                               !media_path_ok("thumbnails/photo/a.jpg") && !media_path_ok("photo/a.meta") &&
	                                               !media_path_ok("photo//a.jpg") && !media_path_ok("photo/a b.jpg") && !media_path_ok("photo/") &&
	                                               !media_path_ok("photo/a.jpg/") && !media_path_ok(NULL) && !media_path_ok("photo/x.jpg%00.txt"));
	ok("media: the type by the ending", strcmp(media_type("a/b.webm"), "video/webm") == 0 && strcmp(media_type("a/b.JPG"), "image/jpeg") == 0 &&
	                                        strcmp(media_type("a.b/c"), "") == 0);
	long long from, to;
	bool partial;
	ok("media: no Range, the whole file", media_range(NULL, 1000, &from, &to, &partial) && from == 0 && to == 999 && !partial &&
	                                          media_range("", 1000, &from, &to, &partial) && !partial);
	ok("media: a range from to", media_range("bytes=100-199", 1000, &from, &to, &partial) && from == 100 && to == 199 && partial);
	ok("media: a range to the end, and one past it", media_range("bytes=900-", 1000, &from, &to, &partial) && from == 900 && to == 999 &&
	                                                     media_range("bytes=900-5000", 1000, &from, &to, &partial) && to == 999);
	ok("media: the last bytes", media_range("bytes=-300", 1000, &from, &to, &partial) && from == 700 && to == 999 &&
	                                media_range("bytes=-5000", 1000, &from, &to, &partial) && from == 0);
	ok("media: ranges that cannot be served", !media_range("bytes=1000-", 1000, &from, &to, &partial) && !media_range("bytes=5-2", 1000, &from, &to, &partial) &&
	                                              !media_range("bytes=0-1,5-6", 1000, &from, &to, &partial) && !media_range("items=0-1", 1000, &from, &to, &partial) &&
	                                              !media_range("bytes=-0", 1000, &from, &to, &partial) && !media_range("bytes=x-", 1000, &from, &to, &partial));

	/* A captures folder like the console's: two screenshots, a video, the files beside them. */
	char root[128], dir[256], file[300];
	snprintf(root, sizeof(root), "build/config/media-%d", (int)getpid());
	const char* dirs[] = { "", "/photo", "/photo/NPXS40087", "/photo/NPXS40087/PPSA38500", "/photo/NPXS40087/PPSA38500/1f5", "/video",
		               "/video/NPXS40087", "/video/NPXS40087/CUSA00341", "/video/NPXS40087/CUSA00341/0a1" };
	for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
		snprintf(dir, sizeof(dir), "%s%s", root, dirs[i]);
		mkdir(dir, 0755);
	}
	const struct {
		const char* rel;
		long long when;
	} files[] = { { "photo/NPXS40087/PPSA38500/1f5/old.jpg", 1000 }, { "photo/NPXS40087/PPSA38500/1f5/old.meta", 1000 },
		      { "photo/NPXS40087/PPSA38500/1f5/new.jpg", 3000 }, { "video/NPXS40087/CUSA00341/0a1/clip.webm", 2000 } };
	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		snprintf(file, sizeof(file), "%s/%s", root, files[i].rel);
		FILE* f = fopen(file, "w");
		if (f) fputs("data", f), fclose(f);
		struct utimbuf times = { (time_t)files[i].when, (time_t)files[i].when };
		utime(file, &times);
	}
	static char text[4096];
	Buf b;
	buf_init(&b, text, sizeof(text));
	const int n = media_list(root, 10, &b);
	ok("media: the list, newest first, with type and game, without the files beside them",
	   n == 3 && strstr(text, "{\"items\":[{\"type\":\"photo\",\"title_id\":\"PPSA38500\",\"path\":\"photo/NPXS40087/PPSA38500/1f5/new.jpg\",\"size\":4,\"time\":3000},"
	                          "{\"type\":\"video\",\"title_id\":\"CUSA00341\",\"path\":\"video/NPXS40087/CUSA00341/0a1/clip.webm\"") &&
	       !strstr(text, ".meta") && strstr(text, "\"total\":3}"));
	buf_init(&b, text, sizeof(text));
	ok("media: at most as many as asked", media_list(root, 1, &b) == 1 && strstr(text, "\"total\":3}"));
	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		snprintf(file, sizeof(file), "%s/%s", root, files[i].rel);
		remove(file);
	}
	for (size_t i = sizeof(dirs) / sizeof(dirs[0]); i-- > 0;) {
		snprintf(dir, sizeof(dir), "%s%s", root, dirs[i]);
		rmdir(dir);
	}
}

/* A query packet with one question; name dotted, labels written out. */
static size_t mdns_query(unsigned char* out, const char* name, int type)
{
	memset(out, 0, 12);
	out[5] = 1;
	size_t at = 12;
	const char* p = name;
	while (*p) {
		const char* dot = strchr(p, '.');
		const size_t n = dot ? (size_t)(dot - p) : strlen(p);
		out[at++] = (unsigned char)n;
		memcpy(out + at, p, n);
		at += n;
		p += n + (dot ? 1 : 0);
	}
	out[at++] = 0;
	out[at++] = 0, out[at++] = (unsigned char)type, out[at++] = 0, out[at++] = 1;
	return at;
}

static bool has_bytes(const unsigned char* hay, size_t len, const char* needle)
{
	const size_t n = strlen(needle);
	for (size_t i = 0; i + n <= len; i++)
		if (memcmp(hay + i, needle, n) == 0) return true;
	return false;
}

static void test_mdns(void)
{
	mdns_service s;
	memset(&s, 0, sizeof(s));
	snprintf(s.instance, sizeof(s.instance), "PS5 a1b2c3");
	snprintf(s.host, sizeof(s.host), "ps-export-bridge-aabbcca1b2c3");
	s.port = 9161;
	s.ip[0] = 192, s.ip[1] = 168, s.ip[2] = 1, s.ip[3] = 23;
	snprintf(s.txt[0], sizeof(s.txt[0]), "id=aabbcca1b2c3");
	unsigned char q[300], a[1024];
	ok("mdns: a question for the service type", mdns_wanted(q, mdns_query(q, "_ps-bridge._tcp.local", 12), &s));
	ok("mdns: any type is fine too", mdns_wanted(q, mdns_query(q, "_ps-bridge._tcp.local", 255), &s));
	ok("mdns: the host name", mdns_wanted(q, mdns_query(q, "ps-export-bridge-aabbcca1b2c3.local", 1), &s));
	ok("mdns: someone else's service is not ours", !mdns_wanted(q, mdns_query(q, "_googlecast._tcp.local", 12), &s));
	q[2] = 0x84;
	ok("mdns: an answer is no question", !mdns_wanted(q, 40, &s));
	const size_t n = mdns_answer(&s, a, sizeof(a));
	const unsigned char port[2] = { 9161 >> 8, 9161 & 0xFF }, ip[4] = { 192, 168, 1, 23 };
	bool port_in = false, ip_in = false;
	for (size_t i = 0; i + 4 <= n; i++) ip_in |= memcmp(a + i, ip, 4) == 0;
	for (size_t i = 0; i + 2 <= n; i++) port_in |= memcmp(a + i, port, 2) == 0;
	ok("mdns: the answer names instance, host and TXT", n > 12 && a[7] == 4 && has_bytes(a, n, "PS5 a1b2c3") &&
	                                                       has_bytes(a, n, "ps-export-bridge-aabbcca1b2c3") && has_bytes(a, n, "id=aabbcca1b2c3"));
	ok("mdns: with port and address", port_in && ip_in);
	ok("mdns: too small a buffer gives nothing", mdns_answer(&s, a, 40) == 0);
}

static void test_pair(void)
{
	pair_state p;
	memset(&p, 0, sizeof(p));
	ok("pair: no code, nothing to take", !pair_take(&p, "000000", 100) && pair_left(&p, 100) == 0);
	pair_open(&p, 42, 100);
	ok("pair: six digits", strcmp(p.code, "000042") == 0 && pair_left(&p, 100) == PAIR_SECONDS);
	ok("pair: the right code once", pair_take(&p, "000042", 101) && !pair_take(&p, "000042", 102));
	pair_open(&p, 123456, 200);
	ok("pair: too late", !pair_take(&p, "123456", 200 + PAIR_SECONDS));
	pair_open(&p, 123456, 300);
	ok("pair: two wrong guesses keep it", !pair_take(&p, "111111", 301) && !pair_take(&p, "222222", 302) && pair_left(&p, 303) > 0);
	ok("pair: the third closes it", !pair_take(&p, "333333", 303) && !pair_take(&p, "123456", 304));
	pair_open(&p, 7, 400);
	ok("pair: a short guess is wrong", !pair_take(&p, "7", 401));
}

static void test_captures(void)
{
	/* A folder of its own per run: several runs may test at once. */
	char root[128], sub[160], path[512], file[200];
	long long changed = 0, size = 0;
	snprintf(root, sizeof(root), "build/config/captures-%d", (int)getpid());
	snprintf(sub, sizeof(sub), "%s/PPSA00001", root);
	mkdir(root, 0755);
	ok("captures: an empty folder has none", !captures_newest(root, 4, path, sizeof(path), &changed, &size) && path[0] == 0);
	mkdir(sub, 0755);
	const struct {
		const char* name;
		const char* text;
		long long when;
	} files[] = { { "old.jpg", "old", 1000 }, { "new.PNG", "newer", 3000 }, { "clip.mp4", "video", 9000 }, { ".hidden.jpg", "x", 9500 } };
	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		snprintf(file, sizeof(file), "%s/%s", i == 0 ? root : sub, files[i].name);
		FILE* f = fopen(file, "w");
		if (f) fputs(files[i].text, f), fclose(f);
		struct utimbuf times = { (time_t)files[i].when, (time_t)files[i].when };
		utime(file, &times);
	}
	ok("captures: the newest picture, also in a folder below, whatever the case of its ending; no video, no hidden file",
	   captures_newest(root, 4, path, sizeof(path), &changed, &size) && strstr(path, "/PPSA00001/new.PNG") && changed == 3000 && size == 5);
	ok("captures: not deeper than asked", captures_newest(root, 0, path, sizeof(path), &changed, &size) && strstr(path, "/old.jpg") && changed == 1000);
	static char text[600];
	Buf b;
	buf_init(&b, text, sizeof(text));
	discovery_screenshot_state(path, 1700000000, &b);
	buf_init(&b, text, sizeof(text));
	discovery_screenshot_state("/user/av_contents/photo/NPXS40087/PPSA38500/1f5/20261206_044343_00969866.jpg", 1700000000, &b);
	ok("captures: the game a screenshot is from, out of its path",
	   strcmp(text, "{\"file\":\"20261206_044343_00969866.jpg\",\"title_id\":\"PPSA38500\",\"game_entity\":\"image.ps5_game_ppsa38500\",\"taken\":\"2023-11-14T22:13:20Z\"}") == 0);
	buf_init(&b, text, sizeof(text));
	discovery_screenshot_state(path, 1700000000, &b);
	ok("captures: the attributes name the file and the time", strcmp(text, "{\"file\":\"old.jpg\",\"taken\":\"2023-11-14T22:13:20Z\"}") == 0);
	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		snprintf(file, sizeof(file), "%s/%s", i == 0 ? root : sub, files[i].name);
		remove(file);
	}
	rmdir(sub);
	rmdir(root);
}

static void test_psn_social(void)
{
	long long ids[4];
	ok("social: friends' numbers", psn_friends_from_json("{\"friends\":[\"111\",\"222\", \"333\"]}", ids, 4) == 3 &&
	                                  ids[0] == 111 && ids[2] == 333);
	ok("social: no friends", psn_friends_from_json("{\"friends\":[]}", ids, 4) == 0 && psn_friends_from_json(NULL, ids, 4) == 0);
	psn_presence p[3];
	const char* presences =
		"{\"basicPresences\":[{\"accountId\":\"111\",\"availability\":\"availableToPlay\","
		"\"primaryPlatformInfo\":{\"onlineStatus\":\"online\",\"platform\":\"ps5\"},"
		"\"gameTitleInfoList\":[{\"npTitleId\":\"PPSA38500_00\",\"titleName\":\"Grand Theft Auto VI\"}]},"
		"{\"accountId\":\"222\",\"primaryPlatformInfo\":{\"onlineStatus\":\"offline\",\"platform\":\"PS4\"}}]}";
	const int n = psn_presences_from_json(presences, p, 3);
	ok("social: presences read", n == 2 && p[0].account == 111 && p[0].online && strcmp(p[0].platform, "PS5") == 0);
	ok("social: what a friend plays", strcmp(p[0].game, "Grand Theft Auto VI") == 0 && strncmp(p[0].title_id, "PPSA38500", 9) == 0);
	ok("social: offline, no game", !p[1].online && p[1].game[0] == 0 && strcmp(p[1].platform, "PS4") == 0);
	char names[2][32];
	ok("social: names in the order asked",
	   psn_online_ids_from_json("{\"profiles\":[{\"onlineId\":\"alpha\"},{\"onlineId\":\"beta\"}]}", names, 2) == 2 &&
	       strcmp(names[1], "beta") == 0);
	psn_group g[2];
	const char* groups = "{\"groups\":[{\"groupId\":\"g1\",\"groupName\":{\"value\":\"Squad\"},\"modifiedTimestamp\":\"1796000000000\","
	                     "\"existsNewArrival\":true},{\"groupId\":\"g2\",\"modifiedTimestamp\":1795000000000,\"existsNewArrival\":false}]}";
	ok("social: chats with something new", psn_groups_from_json(groups, g, 2) == 2 && g[0].new_arrival && !g[1].new_arrival &&
	                                           strcmp(g[0].name, "Squad") == 0 && strcmp(g[1].modified, "1795000000000") == 0);
}

static void test_psn_lists(void)
{
	/* Shaped like Sony's answers of 2026-12-06, with invented games. */
	const char titles[] =
	    "{\"trophyTitles\":[{\"npServiceName\":\"trophy2\",\"npCommunicationId\":\"NPWR11111_00\",\"trophyTitleName\":\"Star \\\"Run\\\" \\u00ae\","
	    "\"trophyTitleIconUrl\":\"https://example.invalid/a.png\",\"trophyTitlePlatform\":\"PS5\",\"definedTrophies\":{\"bronze\":28,\"silver\":15,"
	    "\"gold\":2,\"platinum\":1},\"progress\":25,\"earnedTrophies\":{\"bronze\":12,\"silver\":3,\"gold\":0,\"platinum\":0},"
	    "\"lastUpdatedDateTime\":\"2025-12-04T19:16:41Z\"},\n {\"npServiceName\":\"trophy\",\"npCommunicationId\":\"NPWR22222_00\","
	    "\"trophyTitleName\":\"Old Road\",\"trophyTitlePlatform\":\"PS4\",\"definedTrophies\":{\"bronze\":10,\"silver\":0,\"gold\":0,\"platinum\":0},"
	    "\"progress\":100,\"earnedTrophies\":{\"bronze\":10,\"silver\":0,\"gold\":0,\"platinum\":0}}],\"totalItemCount\":2}";
	const char games[] =
	    "{\"titles\":[{\"titleId\":\"PPSA01111_00\",\"name\":\"STAR RUN\",\"imageUrl\":\"https://example.invalid/b.png\",\"category\":\"ps5_native_game\","
	    "\"playCount\":24,\"concept\":{\"id\":1,\"titleIds\":[\"CUSA01111_00\",\"PPSA01111_00\",\"PPSA09999_00\"],\"name\":\"Wrong name\","
	    "\"media\":{\"images\":[{\"url\":\"https://example.invalid/c.png\",\"type\":\"MASTER\"}]}},\"firstPlayedDateTime\":\"2023-02-10T18:00:00.12Z\","
	    "\"lastPlayedDateTime\":\"2025-12-04T19:20:00Z\",\"playDuration\":\"PT228H56M33S\"},"
	    "{\"titleId\":\"CUSA03333_00\",\"name\":\"No Cups\",\"category\":\"ps4_game\",\"playCount\":2,\"playDuration\":\"PT45M\"}],"
	    "\"nextOffset\":2,\"totalItemCount\":2}";
	static psn_set sets[4];
	static psn_played played[4];
	const int set_count = psn_sets_from_json(titles, sets, 4), played_count = psn_played_from_json(games, played, 4);
	ok("psn: the trophy sets of an answer", set_count == 2 && strcmp(sets[0].set, "NPWR11111_00") == 0 &&
	       strcmp(sets[0].name, "Star \"Run\" \xc2\xae") == 0 && strcmp(sets[0].platform, "PS5") == 0 && sets[0].progress == 25 &&
	       sets[0].earned == 15 && sets[0].trophies == 46 && strcmp(sets[0].updated, "2025-12-04T19:16:41Z") == 0 &&
	       strcmp(sets[1].service, "trophy") == 0 && sets[1].earned == 10 && sets[1].updated[0] == 0);
	ok("psn: the played games of an answer, the game's own name and not its concept's", played_count == 2 &&
	       strcmp(played[0].title_id, "PPSA01111") == 0 && strcmp(played[0].name, "STAR RUN") == 0 && played[0].sessions == 24 &&
	       played[0].seconds == 228 * 3600 + 56 * 60 + 33 && strstr(played[0].ids, "PPSA09999_00") && strcmp(played[0].alias, "Wrong name") == 0 && played[1].seconds == 45 * 60 &&
	       strcmp(played[1].first, "") == 0);
	ok("psn: a duration", psn_duration("PT1H") == 3600 && psn_duration("PT12.6S") == 13 && psn_duration("soon") == 0 && psn_duration(NULL) == 0);
	ok("psn: a cut answer or another one has no entries", psn_sets_from_json("{\"trophyTitles\":[{\"npCommunicationId\":\"NPWR1", sets, 4) == 0 &&
	       psn_sets_from_json("{\"error\":{\"message\":\"no\"}}", sets, 4) == 0 && psn_played_from_json(NULL, played, 4) == 0);
	psn_sets_from_json(titles, sets, 4);

	/* The console: the first set, one trophy ahead and with another region's title; and a set the account lacks. */
	static trophy_game console[2];
	static char text[8192];
	Buf b;
	memset(console, 0, sizeof(console));
	snprintf(console[0].set, sizeof(console[0].set), "NPWR11111_00");
	snprintf(console[0].title_id, sizeof(console[0].title_id), "PPSA09999");
	snprintf(console[0].name, sizeof(console[0].name), "Star Run");
	console[0].s.earned = 16;
	console[0].s.total = 46;
	console[0].played_s = 7200;
	snprintf(console[1].set, sizeof(console[1].set), "NPWR33333_00");
	snprintf(console[1].name, sizeof(console[1].name), "Offline Only");
	buf_init(&b, text, sizeof(text));
	psn_merge_json(console, 2, sets, set_count, played, played_count, "", &b);
	ok("psn merge: one row per set, the console ahead, the account's play time through the game's other title ID",
	   !b.truncated && strstr(text, "{\"status\":\"console ahead\",\"set\":\"NPWR11111_00\",\"title_id\":\"PPSA09999\",\"platform\":\"PS5\",\"name\":\"Star Run\"") &&
	       strstr(text, "\"console\":{\"progress\":0,\"earned\":16,\"trophies\":46,\"last_earned\":0,\"seconds\":7200,\"sessions\":0,\"changed\":0}") &&
	       strstr(text, "\"psn\":{\"progress\":25,\"earned\":15,\"trophies\":46,\"updated\":\"2025-12-04T19:16:41Z\",\"service\":\"trophy2\"}") &&
	       strstr(text, "\"psn_play\":{\"seconds\":824193,\"sessions\":24,\"first\":\"2023-02-10T18:00:00.12Z\""));
	ok("psn merge: sets of one side only, and a played game without trophies",
	   strstr(text, "{\"status\":\"console only\",\"set\":\"NPWR33333_00\"") && strstr(text, "{\"status\":\"psn only\",\"set\":\"NPWR22222_00\"") &&
	       strstr(text, "\"played_without_trophies\":[{\"sessions\":2,\"title_id\":\"CUSA03333\",\"platform\":\"PS4\",\"name\":\"No Cups\""));
	buf_init(&b, text, sizeof(text));
	psn_merge_json(console, 2, sets, set_count, played, played_count, "PS5", &b);
	ok("psn merge: one platform only", strstr(text, "NPWR11111_00") && strstr(text, "NPWR33333_00") && !strstr(text, "NPWR22222_00") &&
	                                       !strstr(text, "CUSA03333"));

	/* Sony names a title's set: a played game whose name and title match nothing joins its set all the same. */
	const char named[] = "{\"titles\":[{\"npTitleId\":\"CUSA03333_00\",\"trophyTitles\":[{\"npServiceName\":\"trophy2\","
	                     "\"npCommunicationId\":\"NPWR33333_00\",\"rarestTrophies\":[{\"trophyId\":3}]}]},"
	                     "{\"npTitleId\":\"PPSA01111_00\",\"trophyTitles\":[]}]}";
	ok("psn: the trophy set of a title, and a title without one", psn_title_sets_from_json(named, played, played_count) == 2 &&
	       strcmp(played[1].set, "NPWR33333_00") == 0 && played[1].asked && played[0].set[0] == 0 && played[0].asked);
	buf_init(&b, text, sizeof(text));
	psn_merge_json(console, 2, sets, set_count, played, played_count, "", &b);
	ok("psn merge: play time joins by the set Sony names for the title",
	   strstr(text, "\"name\":\"Offline Only\",\"icon\":\"\",\"console\":{\"progress\":0,\"earned\":0,\"trophies\":0,\"last_earned\":0,\"seconds\":0,\"sessions\":0,\"changed\":0},"
	                "\"psn_play\":{\"seconds\":2700") && strstr(text, "\"played_without_trophies\":[]"));

	static psn_trophy trophies[8];
	const char defined[] = "{\"trophySetVersion\":\"01.00\",\"trophies\":[{\"trophyId\":0,\"trophyHidden\":false,\"trophyType\":\"platinum\","
	                       "\"trophyName\":\"All of them\",\"trophyDetail\":\"Earn every other trophy\",\"trophyIconUrl\":\"https://example.invalid/0.png\"},"
	                       "{\"trophyId\":1,\"trophyHidden\":true,\"trophyType\":\"bronze\",\"trophyName\":\"First step\",\"trophyDetail\":\"Start\"}]}";
	const char mine[] = "{\"trophies\":[{\"trophyId\":0,\"trophyHidden\":false,\"earned\":false,\"trophyType\":\"platinum\",\"trophyEarnedRate\":\"1.9\"},"
	                    "{\"trophyId\":1,\"trophyHidden\":true,\"earned\":true,\"earnedDateTime\":\"2023-11-18T13:18:46Z\",\"trophyType\":\"bronze\","
	                    "\"trophyEarnedRate\":\"80.6\"}]}";
	ok("psn: a set's trophies from what it defines and what the account earned",
	   psn_trophies_from_json(defined, mine, trophies, 8) == 2 && strcmp(trophies[0].name, "All of them") == 0 && !trophies[0].earned &&
	       strcmp(trophies[0].rate, "1.9") == 0 && trophies[1].hidden && trophies[1].earned &&
	       strcmp(trophies[1].earned_at, "2023-11-18T13:18:46Z") == 0 && strcmp(trophies[1].grade, "bronze") == 0);
	ok("psn: the account's side alone still says what is earned", psn_trophies_from_json(NULL, mine, trophies, 8) == 2 && trophies[1].earned &&
	                                                                  trophies[1].name[0] == 0 && psn_trophies_from_json(NULL, NULL, trophies, 8) == 0);
	psn_trophies_from_json(defined, mine, trophies, 8);
	buf_init(&b, text, sizeof(text));
	psn_trophies_json("NPWR11111_00", trophies, 2, &b);
	ok("psn: the trophies as JSON", strstr(text, "{\"ok\":true,\"set\":\"NPWR11111_00\",\"trophies\":[{\"id\":0,\"hidden\":false,\"earned\":false,\"grade\":\"platinum\"") &&
	                                    strstr(text, "{\"id\":1,\"hidden\":true,\"earned\":true,\"grade\":\"bronze\",\"name\":\"First step\",\"detail\":\"Start\",\"icon\":\"\","
	                                                 "\"earned_at\":\"2023-11-18T13:18:46Z\",\"rate\":\"80.6\"}]}"));
	memset(played[1].set, 0, sizeof(played[1].set));

	/* The sensor with a game's trophies: the console earned trophy 0, which the account does not know yet; the
	   account has trophy 1, the console's file does not. Names come from the console's metadata when it has some. */
	const trophy_entry mine_here[2] = { { 0, 1, true, 1700000000 }, { 1, 4, false, 0 } };
	const char meta[] = "{\"trophies\":[{\"id\":\"0001\",\"name\":\"Erster Schritt\",\"detail\":\"Starte\"}]}";
	snprintf(trophies[0].icon, sizeof(trophies[0].icon), "https://example.invalid/set/0.png");
	snprintf(trophies[1].icon, sizeof(trophies[1].icon), "https://example.invalid/set/1.png");
	buf_init(&b, text, sizeof(text));
	discovery_trophy_sensor_state(&console[0], mine_here, 2, meta, strlen(meta), trophies, 2, &b);
	ok("trophy sensor: every trophy, earned on either side, with the network's rarity and icon",
	   !b.truncated && strncmp(text, "{\"earned\":2,\"total\":2,\"set\":\"NPWR11111_00\",\"icon_base\":\"https://example.invalid/set/\",\"trophies\":[", 96) == 0 &&
	       strstr(text, "{\"id\":0,\"grade\":\"platinum\",\"earned\":true,\"name\":\"All of them\",\"description\":\"Earn every other trophy\",\"earned_at\":\"2023-11-14T22:13:20Z\",\"rate\":1.9,\"icon\":\"0.png\"}") &&
	       strstr(text, "{\"id\":1,\"grade\":\"bronze\",\"earned\":true,\"name\":\"Erster Schritt\",\"description\":\"Starte\",\"earned_at\":\"2023-11-18T13:18:46Z\",\"rate\":80.6,\"icon\":\"1.png\"}]}"));
	buf_init(&b, text, sizeof(text));
	discovery_trophy_sensor_state(&console[0], mine_here, 2, NULL, 0, NULL, 0, &b);
	ok("trophy sensor: without the network and without names, the console's side alone",
	   strstr(text, "{\"earned\":1,\"total\":2,\"set\":\"NPWR11111_00\",\"icon_base\":\"\",\"trophies\":[{\"id\":0,\"grade\":\"platinum\",\"earned\":true,\"name\":\"\",\"description\":\"\",\"earned_at\":") &&
	       strstr(text, "{\"id\":1,\"grade\":\"bronze\",\"earned\":false,\"name\":\"\",\"description\":\"\"}]}"));
	/* Ticked games only the account has become games of their own: a set, and a played title without one. */
	static trophy_game sent[4];
	sent[0] = console[0];
	const int sent_count = psn_merge_account_games("NPWR22222_00,CUSA03333,NPWR11111_00", sets, set_count, played, played_count, sent, 1, 4);
	ok("psn merge: ticked games of the account that the console lacks", sent_count == 3 && strcmp(sent[1].set, "NPWR22222_00") == 0 &&
	       strcmp(sent[1].name, "Old Road") == 0 && sent[1].s.earned == 10 && sent[1].s.progress == 100 && sent[1].psn_trophies == 10 &&
	       strcmp(sent[2].title_id, "CUSA03333") == 0 && sent[2].set[0] == 0 && sent[2].psn_played_s == 2700 &&
	       psn_merge_account_games("", sets, set_count, played, played_count, sent, 1, 4) == 1);
	char online_id[32], avatar[128];
	bool plus = false;
	ok("psn: the account's name, largest avatar and PS Plus",
	   psn_profile_from_json("{\"onlineId\":\"some_one\",\"aboutMe\":\"\",\"avatars\":[{\"size\":\"s\",\"url\":\"https://example.invalid/s.png\"},"
	                         "{\"size\":\"xl\",\"url\":\"https://example.invalid/xl.png\"}],\"isPlus\":true}",
	                         online_id, sizeof(online_id), avatar, sizeof(avatar), &plus) &&
	       strcmp(online_id, "some_one") == 0 && strcmp(avatar, "https://example.invalid/xl.png") == 0 && plus &&
	       !psn_profile_from_json("{\"error\":{}}", online_id, sizeof(online_id), avatar, sizeof(avatar), &plus));

	psn_merge_game(&console[0], sets, set_count, played, played_count);
	psn_merge_game(&console[1], sets, set_count, played, played_count);
	buf_init(&b, text, sizeof(text));
	discovery_trophy_game(&console[0], false, &b);
	ok("psn merge: a game's attributes for Home Assistant carry the account's side",
	   strstr(text, "\"account_played_hours\":228.9,\"account_sessions\":24,\"account_last_played\":\"2025-12-04T19:20:00Z\",\"icon_url\":\"https://example.invalid/a.png\",\"psn_progress\":25,\"psn_earned\":15,\"psn_trophies\":46") != NULL);
	buf_init(&b, text, sizeof(text));
	discovery_trophy_game(&console[1], false, &b);
	ok("psn merge: a game the account does not know has none of them", !strstr(text, "psn_") && !strstr(text, "account_"));
}

static void test_nanodns(void)
{
	/* The overrides and exceptions nanoDNS ships with, and its three upstream servers. */
	const char ini[] = "# NanoDNS configuration\n[general]\nbind=127.0.0.1\n\n[upstream]\nserver=77.88.8.8\nserver = 8.8.8.8\nserver=1.1.1.1\n"
	                   "timeout_ms=1500\n\n[overrides]\n*.playstation.com=0.0.0.0\nplaystation.com=0.0.0.0\n*.playstation.net=0.0.0.0\n"
	                   "# *.example.com=192.168.0.10\nlocal.test = 10.0.0.42\r\n\n[exceptions]\nfeature.api.playstation.com\n"
	                   "*.stun.playstation.net\n# auth.api.playstation.net\n";
	char rule[96];
	ok("nanodns: a name an override blocks, with the rule", nanodns_override(ini, "m.np.playstation.com", rule, sizeof(rule)) &&
	                                                            strcmp(rule, "*.playstation.com=0.0.0.0") == 0);
	ok("nanodns: a name no rule names", !nanodns_override(ini, "ca.account.sony.com", rule, sizeof(rule)) && rule[0] == 0);
	ok("nanodns: an exception frees a name", !nanodns_override(ini, "feature.api.playstation.com", rule, sizeof(rule)) &&
	                                             !nanodns_override(ini, "a.stun.playstation.net", rule, sizeof(rule)));
	ok("nanodns: a commented line is no rule, case does not count, spaces around = are fine",
	   nanodns_override(ini, "auth.api.playstation.net", rule, sizeof(rule)) && !nanodns_override(ini, "x.example.com", rule, sizeof(rule)) &&
	       nanodns_override(ini, "M.NP.PlayStation.com", NULL, 0) && nanodns_override(ini, "local.test", rule, sizeof(rule)) &&
	       strcmp(rule, "local.test=10.0.0.42") == 0);
	ok("nanodns: the first upstream that answers DNS over HTTPS", strcmp(nanodns_doh(ini), "https://8.8.8.8/dns-query") == 0);
	ok("nanodns: no file, no list", nanodns_doh("") == NULL && nanodns_doh(NULL) == NULL && nanodns_doh("[upstream]\nserver=77.88.8.8\n") == NULL &&
	                                    !nanodns_override("", "m.np.playstation.com", rule, sizeof(rule)) && !nanodns_override(NULL, "x", rule, sizeof(rule)));
}

/* ------------------------------------------------------------------ GTA VI */

static void test_gta6(void)
{
	ok("gta6: decode XORs with the field's address", gta6_decode(GTA6_U64, 0x1234 ^ 0x1018, 0x1000) == 0x1234 &&
	                                                     gta6_decode(GTA6_U16, 0xabcd0042ull ^ 0x1018, 0x1000) == 0x0042 &&
	                                                     gta6_decode(GTA6_F32, 0xffffffff41420000ull ^ 0x1018, 0x1000) == 0x41420000);
	ok("gta6: only wanted keys of the owner", gta6_wanted(0x00000000d3526971ull, GTA6_OWNER, 0) == 0 &&
	                                             gta6_wanted(0x00000000d3526971ull, 0x25350e5cu, 0) < 0 &&
	                                             gta6_wanted(0xa54f2e443cc7fbb1ull, GTA6_OWNER, 0) < 0);
	const unsigned all = GTA6_TASKS | GTA6_EXPLORATION | GTA6_ACTIVITIES;
	ok("gta6: a line's counter only with its group, under its own owner",
	   gta6_wanted(0x986f9d9bd5188146ull, GTA6_OWNER, 0) < 0 && gta6_wanted(0x986f9d9bd5188146ull, GTA6_OWNER, GTA6_TASKS) >= GTA6_WANTED &&
	   gta6_wanted(0x986f9d9bd5188146ull, 0x25350e5cu, GTA6_TASKS) < 0 && gta6_wanted(0x0000000040af8ecaull, 0xe92206e3u, GTA6_ACTIVITIES) >= GTA6_WANTED &&
	   gta6_wanted(0x0000000040af8ecaull, GTA6_OWNER, GTA6_ACTIVITIES) < 0 && gta6_wanted_count(0) == GTA6_WANTED && gta6_wanted_count(all) == 65);
	static gta6_raw raw;
	memset(&raw, 0, sizeof(raw));
	int wanted = 0, basic = 0;
	for (size_t i = 0; i < sizeof(GTA6_FIXTURE) / sizeof(GTA6_FIXTURE[0]); i++) {
		const int index = gta6_wanted(GTA6_FIXTURE[i].key, GTA6_FIXTURE[i].owner, all);
		wanted += index >= 0;
		basic += gta6_wanted(GTA6_FIXTURE[i].key, GTA6_FIXTURE[i].owner, 0) >= 0;
		gta6_take(&raw, index, GTA6_FIXTURE[i].type, GTA6_FIXTURE[i].value);
	}
	gta6_values v;
	ok("gta6: the fixture holds each wanted entry once", wanted == gta6_wanted_count(all) && basic == GTA6_WANTED);
	ok("gta6: a full table gives values", gta6_summary(&raw, all, &v));
	/* Each line's figure in the dump: the counter where one is kept, else the percentage as a count; the larger
	   of the two where both are (video games: counter 0, 75 % of 4). */
	static const double LINES[GTA6_DETAILS] = { 0, 0, 0, 0, 600, 0, 0, 0, 0, /* tasks */
		                                    5, 0, 1, 6, 4, 1, 0, 0, 0,    /* exploration (kenton: counter 6, capped) */
		                                    0, 0, 0, 3, 0, 0, 1, 0, 2, 2, 0 /* activities */ };
	int right = 0;
	for (int i = 0; i < GTA6_DETAILS; i++) right += v.detail[i] > LINES[i] - 1e-6 && v.detail[i] < LINES[i] + 1e-6;
	ok("gta6: all 29 lines as the dump has them", right == GTA6_DETAILS);
	gta6_values none;
	ok("gta6: no group, no lines", gta6_summary(&raw, 0, &none) && none.groups == 0);
	ok("gta6: overall is the game's own figure", v.overall > 12.1171 - 1e-3 && v.overall < 12.1171 + 1e-3);
	ok("gta6: story", v.story > 15.84 - 1e-3 && v.story < 15.84 + 1e-3);
	ok("gta6: counts", v.optional_tasks == 25 && v.gang_operations == 1 && v.vehicles == 17 && v.weapons == 14 && v.animals == 7);
	ok("gta6: robberies, activities, discovery", v.robberies > 0.0666 && v.robberies < 0.0667 && v.activities > 10.940 &&
	                                                v.activities < 10.941 && v.discovery > 14.499 && v.discovery < 14.501);
	ok("gta6: money earned; a play time of 0 is left out", v.have_money && v.money == 12779 && !v.have_play_time);
	gta6_raw more = raw;
	more.value[38] = 250; /* vehicles */
	gta6_values capped;
	ok("gta6: a count stops at the line's total", gta6_summary(&more, 0, &capped) && capped.vehicles == 200);
	more.have[20] = false;
	ok("gta6: a missing line means not ready", !gta6_summary(&more, 0, &capped));

	/* The way to Home Assistant: Prometheus text, readings, the state. */
	static char text[8192];
	Buf b;
	buf_init(&b, text, sizeof(text));
	buf_addf(&b, "%sps5_gta6_installed 1\n", METRICS);
	v.have_play_time = true;
	v.play_hours = 41.25;
	gta6_metrics(&b, "ok", &v);
	readings r;
	memset(&r, 0, sizeof(r));
	sources_parse_metrics(text, strlen(text), &r);
	ok("gta6: read back from the metrics", !b.truncated && strcmp(r.gta6_state, "ok") == 0 && r.gta6_overall.have && r.gta6_vehicles.value == 17 &&
	                                         r.gta6_discovery.have && r.gta6_play_time.value == 41.25 && r.gta6_money.value == 12779 && r.gta6_installed);
	right = 0;
	for (int i = 0; i < GTA6_DETAILS; i++) right += r.gta6_detail[i].have && r.gta6_detail[i].value == LINES[i];
	ok("gta6: the 29 lines read back from the metrics", right == GTA6_DETAILS);
	static char state[DISCOVERY_STATE_MAX];
	const unsigned lines = 1u << M_GTA6_LINES_STORY | 1u << M_GTA6_LINES_TASKS | 1u << M_GTA6_LINES_EXPLORATION |
	                       1u << M_GTA6_LINES_ACTIVITIES | 1u << M_GTA6_LINES_DISCOVERY;
	measure_set(MEASURE_SAFE | 1u << M_GTA6 | lines);
	buf_init(&b, state, sizeof(state));
	discovery_state(&r, &b);
	ok("gta6: the state fits MQTT's buffer and holds the values", !b.truncated &&
	                                                                  strstr(state, "\"gta6_state\":\"ok\"") &&
	                                                                  strstr(state, "\"gta6_overall\":12.12") &&
	                                                                  strstr(state, "\"gta6_animals\":7") &&
	                                                                  strstr(state, "\"gta6_play_time\":41.2") &&
	                                                                  strstr(state, "\"gta6_money_earned\":12779") &&
	                                                                  strstr(state, "\"gta6_narcotics_fenced\":600,") &&
	                                                                  strstr(state, "\"gta6_video_games\":3,") &&
	                                                                  strstr(state, "\"gta6_flamingos_or_playlists_2\":0.00,") &&
	                                                                  strstr(state, "\"gta6_installed\":true"));
	/* Each group's switch: its lines in the state and in discovery, the other groups' not. */
	const struct {
		int measure;
		unsigned group;
		int lines;
	} group[] = { { M_GTA6_LINES_STORY, 0, 0 }, { M_GTA6_LINES_TASKS, GTA6_TASKS, 9 }, { M_GTA6_LINES_EXPLORATION, GTA6_EXPLORATION, 9 },
		      { M_GTA6_LINES_ACTIVITIES, GTA6_ACTIVITIES, 11 }, { M_GTA6_LINES_DISCOVERY, 0, 0 } };
	char topic[192];
	for (size_t g = 0; g < sizeof(group) / sizeof(group[0]); g++) {
		for (int gta6 = 0; gta6 < 2; gta6++) {
			measure_set(MEASURE_SAFE | (unsigned)gta6 << M_GTA6 | 1u << group[g].measure);
			buf_init(&b, state, sizeof(state));
			discovery_state(&r, &b);
			int fields = 0, sent = 0, wrong = 0;
			for (int i = 0; i < GTA6_DETAILS; i++) {
				char key[48];
				snprintf(key, sizeof(key), "\"gta6_%s\":", GTA6_DETAIL[i].name);
				const bool in = strstr(state, key) != NULL;
				fields += in;
				wrong += in != (gta6 && GTA6_DETAIL[i].group == group[g].group);
			}
			for (int i = 0; i < discovery_count(); i++) {
				buf_init(&b, text, sizeof(text));
				discovery_message(i, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
				for (int k = 0; k < GTA6_DETAILS; k++) {
					char object[48];
					snprintf(object, sizeof(object), "/gta6_%s/", GTA6_DETAIL[k].name);
					if (strstr(topic, object)) sent += text[0] != 0;
				}
			}
			char name[96];
			snprintf(name, sizeof(name), "gta6: %s %s gta6: its lines in the state and discovery", measure_names[group[g].measure],
			         gta6 ? "with" : "without");
			ok(name, wrong == 0 && fields == (gta6 ? group[g].lines : 0) && sent == fields);
		}
	}
	measure_set(MEASURE_SAFE | 1u << M_GTA6);
	memset(&r, 0, sizeof(r));
	buf_init(&b, state, sizeof(state));
	discovery_state(&r, &b);
	ok("gta6: without GTA VI the values are null", strstr(state, "\"gta6_state\":null") && strstr(state, "\"gta6_overall\":null"));
	buf_init(&b, text, sizeof(text));
	gta6_metrics(&b, "unsupported_version", NULL);
	sources_parse_metrics(text, strlen(text), &r);
	ok("gta6: an unknown version gives the state, no values", strcmp(r.gta6_state, "unsupported_version") == 0 && !r.gta6_overall.have);
	/* GTA VI closed: the last values stay, from memory and after a restart from the file. */
	static gta6_values kept;
	ok("gta6: the last values survive a restart", gta6_save(&v, "build/config/gta6_last.bin") && gta6_load(&kept, "build/config/gta6_last.bin") &&
	                                                memcmp(&kept, &v, sizeof(v)) == 0);
	FILE* other = fopen("build/config/gta6_last.bin", "r+b");
	if (other) fputc('X', other), fclose(other);
	ok("gta6: a file of another layout is ignored", !gta6_load(&kept, "build/config/gta6_last.bin"));
	remove("build/config/gta6_last.bin");
	ok("gta6: no file, no values", !gta6_load(&kept, "build/config/gta6_last.bin"));
	memset(&r, 0, sizeof(r));
	buf_init(&b, text, sizeof(text));
	gta6_metrics(&b, "saved", &v);
	sources_parse_metrics(text, strlen(text), &r);
	buf_init(&b, state, sizeof(state));
	discovery_state(&r, &b);
	ok("gta6: closed, the state keeps the last values", strstr(state, "\"gta6_state\":\"saved\"") && strstr(state, "\"gta6_overall\":12.12") &&
	                                                      strstr(state, "\"gta6_vehicles\":17"));
	memset(&r, 0, sizeof(r));
	measure_set(MEASURE_SAFE);
	buf_init(&b, state, sizeof(state));
	discovery_state(&r, &b);
	ok("gta6: switched off, the state has no GTA VI values", strstr(state, "gta6_state") == NULL && strstr(state, "gta6_overall") == NULL &&
	                                                            strstr(state, "\"gta6_installed\":false"));
	int removed = 0, entities = 0;
	for (int i = 0; i < discovery_count(); i++) {
		buf_init(&b, state, sizeof(state));
		discovery_message(i, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
		if (strstr(topic, "/gta6_")) entities++, removed += state[0] == 0;
	}
	ok("gta6: switched off, its 41 entities are removed", entities == 41 && removed == 41);
	measure_set(MEASURE_SAFE | 1u << M_GTA6);
	for (int i = 0; i < discovery_count(); i++) {
		buf_init(&b, state, sizeof(state));
		discovery_message(i, "aabbccddeeff", &r, true, "0.1.0", topic, sizeof(topic), &b);
		if (strstr(topic, "/gta6_overall/")) break;
	}
	ok("gta6: entity names start with \"GTA VI - \"", strstr(state, "\"name\":\"GTA VI - Completion\"") != NULL);
	measure_set(MEASURE_SAFE);
}

int main(void)
{
	test_nanodns();
	test_psn();
	test_psn_social();
	test_psn_lists();
	test_pair();
	test_mdns();
	test_captures();
	test_media();
	test_mqtt();
	test_sources();
	test_discovery();
	test_commands();
	test_config();
	test_events();
	test_notifications();
	test_chain();
	test_art();
	test_playtime();
	test_trophies();
	test_gta6();
	printf("\n%s (%d failure%s)\n", g_failures ? "FAIL" : "PASS", g_failures, g_failures == 1 ? "" : "s");
	return g_failures != 0;
}
