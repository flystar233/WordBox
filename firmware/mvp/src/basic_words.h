#pragma once
#include <algorithm>
#include <string.h>

namespace basic_words {
// Exact English headwords, sorted by strcmp for binary search.
constexpr const char *words[] = {
    "April", "December", "February", "Friday", "I", "January", "July", "June",
    "Monday", "November", "October", "Saturday", "September", "Sunday", "Thursday", "Tuesday",
    "Wednesday", "a", "above", "after", "all", "an", "and", "any",
    "apple", "arm", "at", "autumn", "baby", "bag", "banana", "bathroom",
    "because", "bed", "bedroom", "before", "behind", "below", "beside", "between",
    "bicycle", "big", "bike", "bird", "black", "blue", "boat", "book",
    "both", "bowl", "box", "boy", "bread", "brother", "brown", "bus",
    "but", "buy", "cake", "candy", "car", "carrot", "cat", "chair",
    "chicken", "classroom", "clock", "close", "cloud", "coat", "coffee", "cold",
    "come", "cook", "cookie", "cow", "cup", "dad", "desk", "dog",
    "door", "dress", "drink", "duck", "each", "ear", "eat", "egg",
    "eight", "eighteen", "eighty", "elephant", "eleven", "eraser", "every", "eye",
    "face", "father", "fifteen", "fifty", "finger", "fish", "five", "floor",
    "foot", "for", "fork", "forty", "four", "fourteen", "from", "garden",
    "girl", "go", "goodbye", "grandfather", "grandmother", "grape", "gray", "green",
    "hair", "hand", "happy", "hat", "he", "head", "hello", "help",
    "her", "hers", "hi", "him", "his", "homework", "horse", "hot",
    "house", "how", "hundred", "hungry", "if", "in", "into", "it",
    "its", "jacket", "juice", "jump", "kitchen", "knee", "knife", "leg",
    "lemon", "lion", "listen", "look", "me", "milk", "mine", "monkey",
    "moon", "mother", "mouth", "mum", "my", "near", "neck", "nine",
    "nineteen", "ninety", "no", "nose", "notebook", "of", "on", "one",
    "onion", "open", "or", "orange", "our", "ours", "over", "park",
    "peach", "pear", "pen", "pencil", "pig", "pink", "plane", "plate",
    "please", "potato", "purple", "rabbit", "rain", "rainy", "read", "red",
    "rice", "road", "roof", "room", "ruler", "sad", "salt", "school",
    "see", "sell", "seven", "seventeen", "seventy", "she", "sheep", "ship",
    "shirt", "shoe", "shop", "short", "shoulder", "sing", "sister", "sit",
    "six", "sixteen", "sixty", "skirt", "sky", "sleep", "small", "snow",
    "snowy", "sock", "some", "sorry", "soup", "speak", "spoon", "stand",
    "star", "stop", "strawberry", "street", "student", "sugar", "summer", "sun",
    "sunny", "sweater", "swim", "table", "tall", "taxi", "tea", "teacher",
    "ten", "that", "the", "their", "theirs", "them", "these", "they",
    "thirsty", "thirteen", "thirty", "this", "those", "thousand", "three", "tiger",
    "to", "today", "toe", "tomato", "tomorrow", "tongue", "tooth", "twelve",
    "twenty", "two", "umbrella", "under", "us", "walk", "wall", "wash",
    "water", "watermelon", "we", "welcome", "what", "when", "where", "which",
    "white", "who", "why", "wind", "window", "winter", "with", "without",
    "write", "yellow", "yes", "yesterday", "you", "your", "yours", "zero",
    "zoo",
};
constexpr size_t max_length = 11;

inline bool contains(const char *word) {
    return std::binary_search(words, words + sizeof(words) / sizeof(words[0]), word,
                              [](const char *a, const char *b) { return strcmp(a, b) < 0; });
}
}
