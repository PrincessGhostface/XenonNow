#pragma once
#include <string>

// A small JSON reader, enough for NVIDIA's replies. Strings come out as UTF-8.
enum JsonType { JSON_NULL, JSON_BOOL, JSON_NUMBER, JSON_STRING, JSON_ARRAY, JSON_OBJECT };

struct Json {
	JsonType type;
	std::string key;      // set for object members
	std::string text;     // JSON_STRING
	double number;        // JSON_NUMBER, JSON_BOOL (0 or 1)
	Json* child;          // first element or member
	Json* next;
};

// Returns nullptr for malformed input, free the result with JsonFree
Json* JsonParse(const std::string& text);
void JsonFree(Json* json);

Json* JsonGet(const Json* object, const char* key);
// The member as a string; numbers are formatted, anything else gives fallback
std::string JsonString(const Json* object, const char* key, const char* fallback = "");
double JsonNumber(const Json* object, const char* key, double fallback = 0);

// Quotes and escapes text for a JSON document
std::string JsonQuote(const std::string& text);
