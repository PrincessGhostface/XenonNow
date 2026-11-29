#pragma once
#include <string>
#include <vector>

// One store's version of a game (Steam, Epic, ...): each has its own id to launch
struct GameStore {
	std::string appId;
	std::string store;        // STEAM, EPIC, ...
	std::string lastPlayed;   // ISO 8601, empty if never played from this store
	bool owned;               // in this account's library
	bool selected;            // the version GeForce NOW starts by default (the web client's choice)
};

// GeForce NOW's game list from its GraphQL API (games.geforce.com), the same query the open clients make
struct Game {
	std::string appId;        // numeric id CloudMatch launches: stores[0]'s
	std::string title;        // ASCII for the console's font
	std::string store;        // STEAM, EPIC, ...: appId's
	// Every store GeForce NOW has the game on: the ones this account owns first (the selected one, then by last
	// played), then the rest in the catalog's order, for people whose purchase didn't make it into the library
	std::vector<GameStore> stores;
	std::string lastPlayed;   // ISO 8601, empty if this account never played it
	std::string art;          // the game's tile picture on img.nvidiagrid.net, empty if it has none
	std::string hero;         // a big wide picture for the game's page
	std::string description;  // plain ASCII text, empty if the catalog has none
	std::string genres;       // the catalog's genres in capitals, letters only, each followed by a space: "ACTION RPG ",
	                          // and RTXENABLED for ray-traced games
};

// The picture as a JPEG this many pixels wide: NVIDIA's image server scales and converts it
std::string CatalogImageUrl(const std::string& art, int width);

// The account's "VPC id" the catalog needs, from serverInfo on the provider's servers (base, no trailing slash: NVIDIA's
// CloudMatch, or a partner's like ABYA's, whose ids differ). jwt is the token sent as "GFNJWT <jwt>".
std::string CatalogVpcId(const std::string& jwt, const std::string& base);

// Up to maxGames titles: the account's library (ownedOnly, most recently played first) or the whole catalog by
// relevance. Returns false with error set when nothing could be fetched.
bool CatalogFetch(const std::string& jwt, const std::string& vpcId, bool ownedOnly, size_t maxGames,
	std::vector<Game>& games, std::string& error);
