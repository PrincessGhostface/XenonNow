#include "catalog.h"
#include "platform.h"
#include "http.h"
#include "json.h"
#include <algorithm>
#include <stdio.h>

namespace {

const char* GRAPHQL = "https://games.geforce.com/graphql";
const char* SERVER_INFO = "https://prod.cloudmatchbeta.nvidiagrid.net/v2/serverInfo";
const char* CLIENT_ID = "ec7e38d4-03af-4b58-b131-cfb0495903ab";
const char* CLIENT_VERSION = "2.0.89.154";
const char* UA = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/152.0.0.0 Safari/537.36";
const char* ORIGIN = "https://play.geforcenow.com";
const int PAGE_SIZE = 200;

const char* QUERY =
	"query GetCatalogApps($vpcId: String!, $locale: String!, $sortString: String!, $fetchCount: Int!, $cursor: String!, "
	"$filters: AppFilterFields!) { apps(vpcId: $vpcId, language: $locale, orderBy: $sortString, first: $fetchCount, "
	"after: $cursor, filters: $filters) { items { id title variants { id appStore gfn { library { lastPlayedDate } } } } "
	"pageInfo { hasNextPage endCursor } } }";

std::vector<std::string> Headers(const std::string& jwt, bool graphql) {
	std::vector<std::string> h;
	h.push_back(graphql ? "Accept: application/json, text/plain, */*" : "Accept: application/json");
	h.push_back("Authorization: GFNJWT " + jwt);
	h.push_back(std::string("nv-client-id: ") + CLIENT_ID);
	h.push_back(graphql ? "nv-client-type: NATIVE" : "nv-client-type: BROWSER");
	h.push_back(std::string("nv-client-version: ") + CLIENT_VERSION);
	h.push_back(graphql ? "nv-client-streamer: NVIDIA-CLASSIC" : "nv-client-streamer: WEBRTC");
	h.push_back("nv-device-os: WINDOWS");
	h.push_back("nv-device-type: DESKTOP");
	if (graphql) {
		h.push_back(std::string("Origin: ") + ORIGIN);
		h.push_back(std::string("Referer: ") + ORIGIN + "/");
		h.push_back("nv-device-make: UNKNOWN");
		h.push_back("nv-device-model: UNKNOWN");
		h.push_back("nv-browser-type: CHROME");
	}
	h.push_back(std::string("User-Agent: ") + UA);
	return h;
}

bool AllDigits(const std::string& text) {
	if (text.empty())
		return false;
	for (size_t i = 0; i < text.size(); i++)
		if (text[i] < '0' || text[i] > '9')
			return false;
	return true;
}

// The console's font is ASCII: typographic quotes and dashes become plain ones, trademark signs go, anything else is ?
std::string Ascii(const std::string& utf8) {
	std::string out;
	for (size_t i = 0; i < utf8.size(); ) {
		unsigned char c = (unsigned char)utf8[i];
		if (c < 0x80) {
			out += (char)c;
			i++;
			continue;
		}
		size_t length = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
		unsigned int code = 0;
		if (length == 2 && i + 1 < utf8.size())
			code = ((c & 0x1F) << 6) | (utf8[i + 1] & 0x3F);
		else if (length == 3 && i + 2 < utf8.size())
			code = ((c & 0x0F) << 12) | ((utf8[i + 1] & 0x3F) << 6) | (utf8[i + 2] & 0x3F);
		i += length;
		if (code == 0x2122 || code == 0xAE || code == 0xA9)
			continue;
		if (code == 0x2018 || code == 0x2019)
			out += '\'';
		else if (code == 0x201C || code == 0x201D)
			out += '"';
		else if (code == 0x2013 || code == 0x2014)
			out += '-';
		else if (code == 0xA0)
			out += ' ';
		else if (code >= 0xC0 && code <= 0xFF)
			out += "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"[code - 0xC0];
		else
			out += '?';
	}
	return out;
}

void TakeItem(const Json* item, std::vector<Game>& games) {
	Game game;
	game.title = Ascii(JsonString(item, "title"));
	std::string id = JsonString(item, "id");
	const Json* variants = JsonGet(item, "variants");
	const Json* chosen = nullptr;
	for (const Json* v = variants ? variants->child : nullptr; v; v = v->next) {
		if (!chosen && AllDigits(JsonString(v, "id")))
			chosen = v;
		std::string played = JsonString(JsonGet(JsonGet(v, "gfn"), "library"), "lastPlayedDate");
		if (game.lastPlayed.empty() && !played.empty())
			game.lastPlayed = played;
	}
	if (!chosen && variants && !AllDigits(id))
		chosen = variants->child;
	game.appId = chosen ? JsonString(chosen, "id") : id;
	game.store = chosen ? JsonString(chosen, "appStore") : std::string();
	if (!game.appId.empty() && !game.title.empty())
		games.push_back(game);
}

bool LaterPlayed(const Game& a, const Game& b) {
	if (a.lastPlayed != b.lastPlayed)
		return a.lastPlayed > b.lastPlayed;    // ISO 8601 sorts as text; never played (empty) goes last
	return a.title < b.title;
}

}  // namespace

std::string CatalogVpcId(const std::string& jwt) {
	HttpResponse response;
	std::string error;
	if (HttpRequest("GET", SERVER_INFO, Headers(jwt, false), "", nullptr, response, error) && response.status == 200) {
		Json* reply = JsonParse(response.body);
		std::string id = JsonString(JsonGet(reply, "requestStatus"), "serverId");
		JsonFree(reply);
		if (!id.empty())
			return id;
	}
	Log("Catalog: no VPC id from serverInfo (HTTP %d %s), using GFN-PC", response.status, error.c_str());
	return "GFN-PC";
}

bool CatalogFetch(const std::string& jwt, const std::string& vpcId, bool ownedOnly, size_t maxGames,
	std::vector<Game>& games, std::string& error) {
	games.clear();
	std::string cursor;
	const char* filters = ownedOnly ? "{\"variants\":{\"gfn\":{\"library\":{\"status\":{\"notEquals\":\"NOT_OWNED\"}}}}}" : "{}";
	while (games.size() < maxGames) {
		char numbers[32];
		_snprintf(numbers, sizeof(numbers), "%d", PAGE_SIZE);
		numbers[sizeof(numbers) - 1] = 0;
		std::string body = std::string("{\"query\":") + JsonQuote(QUERY) + ",\"variables\":{\"vpcId\":" + JsonQuote(vpcId) +
			",\"locale\":\"en_US\",\"sortString\":\"itemMetadata.relevance:DESC,sortName:ASC\",\"fetchCount\":" + numbers +
			",\"cursor\":" + JsonQuote(cursor) + ",\"filters\":" + filters + "}}";
		HttpResponse response;
		if (!HttpRequest("POST", GRAPHQL, Headers(jwt, true), body, "application/json", response, error))
			break;
		Json* reply = JsonParse(response.body);
		const Json* apps = JsonGet(JsonGet(reply, "data"), "apps");
		if (response.status != 200 || !apps) {
			const Json* errors = JsonGet(reply, "errors");
			char text[160];
			_snprintf(text, sizeof(text), "HTTP %d %s", response.status,
				errors && errors->child ? JsonString(errors->child, "message").c_str() : "");
			text[sizeof(text) - 1] = 0;
			error = text;
			JsonFree(reply);
			break;
		}
		const Json* items = JsonGet(apps, "items");
		for (const Json* item = items ? items->child : nullptr; item && games.size() < maxGames; item = item->next)
			TakeItem(item, games);
		const Json* page = JsonGet(apps, "pageInfo");
		bool more = JsonGet(page, "hasNextPage") && JsonGet(page, "hasNextPage")->number != 0;
		cursor = JsonString(page, "endCursor");
		JsonFree(reply);
		if (!more || cursor.empty())
			break;
	}
	if (ownedOnly)
		std::stable_sort(games.begin(), games.end(), LaterPlayed);
	Log("Catalog: %u %s", (unsigned)games.size(), ownedOnly ? "games in the library" : "games in the catalog");
	return !games.empty() || error.empty();
}
