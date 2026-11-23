#pragma once
#include <string>
#include <vector>

// GeForce NOW's game list from its GraphQL API (games.geforce.com), the same query the open clients make
struct Game {
	std::string appId;        // numeric id CloudMatch launches
	std::string title;        // ASCII for the console's font
	std::string store;        // STEAM, EPIC, ...
	std::string lastPlayed;   // ISO 8601, empty if this account never played it
};

// The account's "VPC id" the catalog needs, from CloudMatch's serverInfo. jwt is the token sent as "GFNJWT <jwt>".
std::string CatalogVpcId(const std::string& jwt);

// Up to maxGames titles: the account's library (ownedOnly, most recently played first) or the whole catalog by
// relevance. Returns false with error set when nothing could be fetched.
bool CatalogFetch(const std::string& jwt, const std::string& vpcId, bool ownedOnly, size_t maxGames,
	std::vector<Game>& games, std::string& error);
