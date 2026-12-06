#include "psn.h"

#include <curl/curl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "cacert_pem.h"

static size_t discard(char* data, size_t size, size_t count, void* user)
{
	(void)data;
	(void)user;
	return size * count;
}

void psn_probe(Buf* b, const char* address_given)
{
	/* With an address given, the trophy server is asked once more at that address, past the console's own name
	   lookup: that tells a blocked name from a blocked connection. */
	char pinned[96] = "";
	struct curl_slist* pin = NULL;
	if (address_given && address_given[0]) {
		snprintf(pinned, sizeof(pinned), "m.np.playstation.com:443:%s", address_given);
		pin = curl_slist_append(NULL, pinned);
	}
	/* The first is where a sign-in starts, the second where trophies come from (401 without a token is the
	   answer hoped for: the server was reached). The third is a control outside Sony. */
	static const char* const URLS[] = { "https://ca.account.sony.com/api/v1/ssocookie",
		                            "https://m.np.playstation.com/api/trophy/v1/users/me/trophySummary",
		                            "https://api.github.com/zen" };
	static bool ready;
	if (!ready) ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
	buf_addf(b, "{\"curl\":\"%s\",\"probes\":[", curl_version());
	const size_t count = sizeof(URLS) / sizeof(URLS[0]);
	for (size_t n = 0; n < count + (pin ? 1 : 0); n++) {
		const size_t i = n < count ? n : 1; /* the extra round asks the trophy server again */
		CURL* curl = ready ? curl_easy_init() : NULL;
		CURLcode result = CURLE_FAILED_INIT;
		long status = 0;
		char* address = NULL;
		double seconds = 0;
		if (curl) {
			struct curl_blob roots = { (void*)CACERT_PEM, sizeof(CACERT_PEM) - 1, CURL_BLOB_NOCOPY };
			curl_easy_setopt(curl, CURLOPT_URL, URLS[i]);
			curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
			curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
			curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
			curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, discard);
			curl_easy_setopt(curl, CURLOPT_USERAGENT, "ps5-ha/" HA_VERSION);
			curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &roots);
			curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
			curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
			if (n >= count) curl_easy_setopt(curl, CURLOPT_RESOLVE, pin);
			result = curl_easy_perform(curl);
			curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
			curl_easy_getinfo(curl, CURLINFO_PRIMARY_IP, &address);
			curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME, &seconds);
		}
		buf_addf(b, "%s{\"url\":\"%s\",\"address_given\":%s,\"curl\":%d,\"error\":\"%s\",\"status\":%ld,\"ip\":\"%s\",\"seconds\":%.2f}",
		         n ? "," : "", URLS[i], n >= count ? "true" : "false", (int)result,
		         result == CURLE_OK ? "" : curl_easy_strerror(result), status, address ? address : "", seconds);
		if (curl) curl_easy_cleanup(curl);
	}
	curl_slist_free_all(pin);
	buf_addf(b, "]}");
}
