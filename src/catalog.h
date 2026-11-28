#pragma once
#include <string>
#include <vector>

// GeForce NOW's game list from its GraphQL API (games.geforce.com), the same query the open clients make
struct Game {
	std::string appId;        // numeric id CloudMatch launches
	std::string title;        // ASCII for the console's font
	std::string store;        // STEAM, EPIC, ...
	std::string lastPlayed;   // ISO 8601, empty if this account never played it
	std::string art;          // the game's tile picture on img.nvidiagrid.net, empty if it has none
	std::string hero;         // a big wide picture for the game's page
	std::string description;  // plain ASCII text, empty if the catalog has none
	std::string genres;       // the catalog's genres in capitals, letters only, each followed by a space: "ACTION RPG "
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
