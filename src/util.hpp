#ifndef UTIL
#define UTIL
#include <cstring>
#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <utility>
#include <cstdint>
#include <algorithm>
#include <cctype>
#include <functional>
#include <set>
#include <unordered_map>

static std::pair<uint64_t, size_t> readVarint(const std::vector<unsigned char>& data, size_t start_index) {
    uint64_t value = 0;
    size_t i = 0;
    for (; i < 9; ++i) {
        unsigned char byte = data[start_index + i];
        if (i == 8) {
            value = (value << 8) | byte;
            ++i;
            break;
        }
        value = (value << 7) | (byte & 0x7Fu);
        if ((byte & 0x80u) == 0) {
            ++i;
            break;
        }
    }
    return {value, i};
}

static size_t serialTypePayloadLength(uint64_t serial_type_code) {
    switch (serial_type_code) {
        case 0: return 0;
        case 1: return 1;
        case 2: return 2;
        case 3: return 3;
        case 4: return 4;
        case 5: return 6;
        case 6: return 8;
        case 7: return 8;
        case 8: return 0;
        case 9: return 0;
        case 10: return 0;
        case 11: return 0;
        default:
            if (serial_type_code >= 12) {
                if ((serial_type_code % 2) == 0) {
                    return static_cast<size_t>((serial_type_code - 12) / 2);
                } else {
                    return static_cast<size_t>((serial_type_code - 13) / 2);
                }
            }
            return 0;
    }
}

static std::string rstrip_semicolon(const std::string& s) {
    if (!s.empty() && s.back() == ';') return s.substr(0, s.size() - 1);
    return s;
}

static std::string to_upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c){ return static_cast<char>(std::toupper(c)); });
    return s;
}

static std::string trim(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

static int64_t readBigEndianSigned(const unsigned char* bytes, size_t len) {
    int64_t value = 0;
    for (size_t i = 0; i < len; ++i) {
        value = (value << 8) | bytes[i];
    }
    size_t total_bits = len * 8;
    if (len > 0 && (bytes[0] & 0x80u)) {
        if (total_bits < 64) {
            int64_t mask = -1;
            mask <<= total_bits;
            value |= mask;
        }
    }
    return value;
}

static std::string decodeValueToString(const std::vector<unsigned char>& buf, size_t start, uint64_t serial_type_code, size_t len) {
    switch (serial_type_code) {
        case 0: return "";
        case 1: return std::to_string(readBigEndianSigned(&buf[start], 1));
        case 2: return std::to_string(readBigEndianSigned(&buf[start], 2));
        case 3: return std::to_string(readBigEndianSigned(&buf[start], 3));
        case 4: return std::to_string(readBigEndianSigned(&buf[start], 4));
        case 5: return std::to_string(readBigEndianSigned(&buf[start], 6));
        case 6: return std::to_string(readBigEndianSigned(&buf[start], 8));
        case 7: {
            uint64_t u = 0;
            for (size_t i = 0; i < 8; ++i) u = (u << 8) | buf[start + i];
            double d;
            std::memcpy(&d, &u, sizeof(double));
            return std::to_string(d);
        }
        case 8: return "0";
        case 9: return "1";
        default: {
            if (serial_type_code >= 12 && (serial_type_code % 2) == 1) {
                return std::string(reinterpret_cast<const char*>(&buf[start]), len);
            } else {
                return std::string(reinterpret_cast<const char*>(&buf[start]), len);
            }
        }
    }
}

static std::unordered_map<uint32_t, std::vector<unsigned char>> g_pageCache;

static const std::vector<unsigned char>& getPage(std::ifstream& file, unsigned short page_size, uint32_t page_number) {
    auto it = g_pageCache.find(page_number);
    if (it != g_pageCache.end()) return it->second;
    std::vector<unsigned char> page(page_size);
    std::streamoff offset = static_cast<std::streamoff>((static_cast<uint64_t>(page_number) - 1) * static_cast<uint64_t>(page_size));
    file.seekg(offset);
    file.read(reinterpret_cast<char*>(page.data()), page.size());
    auto res = g_pageCache.emplace(page_number, std::move(page));
    return res.first->second;
}

static size_t headerOffsetFor(uint32_t page_number) {
    return (page_number == 1 ? 100 : 0);
}

static uint16_t readBE16(const std::vector<unsigned char>& p, size_t pos) {
    return static_cast<uint16_t>((p[pos] << 8) | p[pos + 1]);
}

static uint32_t readBE32(const std::vector<unsigned char>& p, size_t pos) {
    return (static_cast<uint32_t>(p[pos]) << 24) | (static_cast<uint32_t>(p[pos + 1]) << 16) | (static_cast<uint32_t>(p[pos + 2]) << 8) | static_cast<uint32_t>(p[pos + 3]);
}

static uint64_t getLeafRowidAt(const std::vector<unsigned char>& page, size_t header_off, size_t cell_index) {
    uint16_t num_cells = readBE16(page, header_off + 3);
    size_t cell_ptr_array_off = header_off + 8;
    size_t ptr_pos = cell_ptr_array_off + cell_index * 2;
    uint16_t cell_off = readBE16(page, ptr_pos);
    size_t p = cell_off;
    auto pr = readVarint(page, p);
    p += pr.second;
    pr = readVarint(page, p);
    return pr.first;
}

static int64_t lowerBoundLeafByRowid(const std::vector<unsigned char>& page, size_t header_off, uint64_t target_rowid) {
    uint16_t num_cells = readBE16(page, header_off + 3);
    int64_t lo = 0, hi = static_cast<int64_t>(num_cells) - 1, ans = num_cells;
    while (lo <= hi) {
        int64_t mid = (lo + hi) / 2;
        uint64_t rid = getLeafRowidAt(page, header_off, static_cast<size_t>(mid));
        if (rid >= target_rowid) {
            ans = mid;
            hi = mid - 1;
        } else {
            lo = mid + 1;
        }
    }
    return ans;
}

static uint64_t getInteriorKeyAt(const std::vector<unsigned char>& page, size_t header_off, size_t cell_index) {
    size_t cell_ptr_array_off = header_off + 12;
    size_t ptr_pos = cell_ptr_array_off + cell_index * 2;
    uint16_t cell_off = readBE16(page, ptr_pos);
    size_t p = cell_off + 4;
    auto pr = readVarint(page, p);
    return pr.first;
}

static int64_t firstChildIntersectingRange(const std::vector<unsigned char>& page, size_t header_off, uint64_t min_rowid) {
    uint16_t num_cells = readBE16(page, header_off + 3);
    int64_t lo = 0, hi = static_cast<int64_t>(num_cells) - 1, ans = num_cells; 
    while (lo <= hi) {
        int64_t mid = (lo + hi) / 2;
        uint64_t key = getInteriorKeyAt(page, header_off, static_cast<size_t>(mid));
        if (min_rowid <= key) {
            ans = mid;
            hi = mid - 1;
        } else {
            lo = mid + 1;
        }
    }
    return ans;
}

static bool fetchRowByRowId(std::ifstream& database_file,
                            unsigned short page_size,
                            uint32_t page_number,
                            uint64_t target_rowid,
                            const std::vector<size_t>& target_col_indices,
                            ssize_t rowid_alias_index) {
    const auto& page = getPage(database_file, page_size, page_number);
    size_t header_offset = headerOffsetFor(page_number);
    unsigned char flags = page[header_offset + 0];
    
    if (flags == 0x05) {
        unsigned short num_cells = static_cast<unsigned short>((page[header_offset + 3] << 8) | page[header_offset + 4]);
        size_t cell_ptr_array_offset = header_offset + 12;
        
        for (unsigned short i = 0; i < num_cells; ++i) {
            size_t ptr_pos = cell_ptr_array_offset + (i * 2);
            unsigned short cell_offset = static_cast<unsigned short>((page[ptr_pos] << 8) | page[ptr_pos + 1]);
            uint32_t left_child = (static_cast<uint32_t>(page[cell_offset + 0]) << 24) | (static_cast<uint32_t>(page[cell_offset + 1]) << 16) | (static_cast<uint32_t>(page[cell_offset + 2]) << 8) | static_cast<uint32_t>(page[cell_offset + 3]);
            size_t p = cell_offset + 4;
            auto pr = readVarint(page, p);
            uint64_t key_rowid = pr.first;
            
            if (target_rowid <= key_rowid) {
                return fetchRowByRowId(database_file, page_size, left_child, target_rowid, target_col_indices, rowid_alias_index);
            }
        }
        
        uint32_t right_child = (static_cast<uint32_t>(page[header_offset + 8]) << 24) | (static_cast<uint32_t>(page[header_offset + 9]) << 16) | (static_cast<uint32_t>(page[header_offset + 10]) << 8) | static_cast<uint32_t>(page[header_offset + 11]);
        return fetchRowByRowId(database_file, page_size, right_child, target_rowid, target_col_indices, rowid_alias_index);
        
    } else if (flags == 0x0D) {
        unsigned short num_cells = static_cast<unsigned short>((page[header_offset + 3] << 8) | page[header_offset + 4]);
        size_t btree_header_size = 8;
        size_t cell_ptr_array_offset = header_offset + btree_header_size;
        
        for (unsigned short i = 0; i < num_cells; ++i) {
            size_t ptr_pos = cell_ptr_array_offset + (i * 2);
            unsigned short cell_offset = static_cast<unsigned short>((page[ptr_pos] << 8) | page[ptr_pos + 1]);
            size_t p = cell_offset;
            auto pr = readVarint(page, p);
            p += pr.second;
            pr = readVarint(page, p);
            uint64_t rowid_value = pr.first;
            p += pr.second;
            
            if (rowid_value == target_rowid) {
                size_t record_start = p;
                pr = readVarint(page, record_start);
                uint64_t header_size = pr.first;
                size_t header_size_len = pr.second;
                size_t header_varints_pos = record_start + header_size_len;
                size_t header_end = record_start + static_cast<size_t>(header_size);
                
                std::vector<uint64_t> serial_types;
                size_t hp = header_varints_pos;
                while (hp < header_end) {
                    auto stp = readVarint(page, hp);
                    serial_types.push_back(stp.first);
                    hp += stp.second;
                }
                
                std::vector<size_t> col_lengths(serial_types.size());
                for (size_t k = 0; k < serial_types.size(); ++k) col_lengths[k] = serialTypePayloadLength(serial_types[k]);
                
                std::vector<size_t> col_offsets(serial_types.size());
                size_t acc = 0;
                for (size_t k = 0; k < serial_types.size(); ++k) { 
                    col_offsets[k] = acc; 
                    acc += col_lengths[k]; 
                }
                
                size_t body_pos = header_end;
                for (size_t j = 0; j < target_col_indices.size(); ++j) {
                    size_t col_idx = target_col_indices[j];
                    std::string out;
                    if (static_cast<ssize_t>(col_idx) == rowid_alias_index) {
                        out = std::to_string(static_cast<long long>(rowid_value));
                    } else {
                        size_t start = body_pos + (col_idx < col_offsets.size() ? col_offsets[col_idx] : 0);
                        size_t len = (col_idx < col_lengths.size() ? col_lengths[col_idx] : 0);
                        out = decodeValueToString(page, start, col_idx < serial_types.size() ? serial_types[col_idx] : 0, len);
                    }
                    if (j > 0) std::cout << '|';
                    std::cout << out;
                }
                std::cout << std::endl;
                return true;
            }
        }
        return false;
    } else {
        return false;
    }
}



static void traverseTableBtree(std::ifstream& database_file,
                               unsigned short page_size,
                               uint32_t page_number,
                               const std::vector<std::string>& column_names,
                               const std::vector<size_t>& target_col_indices,
                               bool has_where,
                               size_t where_col_idx,
                               const std::string& where_value,
                               ssize_t rowid_alias_index) {
    std::vector<unsigned char> page(page_size);
    std::streamoff offset = static_cast<std::streamoff>((static_cast<uint64_t>(page_number) - 1) * static_cast<uint64_t>(page_size));
    database_file.seekg(offset);
    database_file.read(reinterpret_cast<char*>(page.data()), page.size());
    size_t header_offset = (page_number == 1 ? 100 : 0);
    unsigned char flags = page[header_offset + 0];
    if (flags == 0x05) {
        unsigned short num_cells = static_cast<unsigned short>((page[header_offset + 3] << 8) | page[header_offset + 4]);
        size_t cell_ptr_array_offset = header_offset + 12;
        for (unsigned short i = 0; i < num_cells; ++i) {
            size_t ptr_pos = cell_ptr_array_offset + (i * 2);
            unsigned short cell_offset = static_cast<unsigned short>((page[ptr_pos] << 8) | page[ptr_pos + 1]);
            uint32_t left_child = (static_cast<uint32_t>(page[cell_offset + 0]) << 24) | (static_cast<uint32_t>(page[cell_offset + 1]) << 16) | (static_cast<uint32_t>(page[cell_offset + 2]) << 8) | static_cast<uint32_t>(page[cell_offset + 3]);
            traverseTableBtree(database_file, page_size, left_child, column_names, target_col_indices, has_where, where_col_idx, where_value, rowid_alias_index);
        }
        uint32_t right_child = (static_cast<uint32_t>(page[header_offset + 8]) << 24) | (static_cast<uint32_t>(page[header_offset + 9]) << 16) | (static_cast<uint32_t>(page[header_offset + 10]) << 8) | static_cast<uint32_t>(page[header_offset + 11]);
        traverseTableBtree(database_file, page_size, right_child, column_names, target_col_indices, has_where, where_col_idx, where_value, rowid_alias_index);
        return;
    } else if (flags != 0x0D) {
        return;
    }
    unsigned short num_cells = static_cast<unsigned short>((page[header_offset + 3] << 8) | page[header_offset + 4]);
    size_t btree_header_size = 8;
    size_t cell_ptr_array_offset = header_offset + btree_header_size;
    for (unsigned short i = 0; i < num_cells; ++i) {
        size_t ptr_pos = cell_ptr_array_offset + (i * 2);
        unsigned short cell_offset = static_cast<unsigned short>((page[ptr_pos] << 8) | page[ptr_pos + 1]);
        size_t p = cell_offset;
        auto pr = readVarint(page, p);
        uint64_t payload_size = pr.first;
        p += pr.second;
        pr = readVarint(page, p);
        uint64_t rowid_value = pr.first;
        p += pr.second;
        size_t record_start = p;
        pr = readVarint(page, record_start);
        uint64_t header_size = pr.first;
        size_t header_size_len = pr.second;
        size_t header_varints_pos = record_start + header_size_len;
        size_t header_end = record_start + static_cast<size_t>(header_size);
        std::vector<uint64_t> serial_types;
        size_t hp = header_varints_pos;
        while (hp < header_end) {
            auto stp = readVarint(page, hp);
            serial_types.push_back(stp.first);
            hp += stp.second;
        }
        std::vector<size_t> col_lengths(serial_types.size());
        for (size_t k = 0; k < serial_types.size(); ++k) col_lengths[k] = serialTypePayloadLength(serial_types[k]);
        std::vector<size_t> col_offsets(serial_types.size());
        size_t acc = 0;
        for (size_t k = 0; k < serial_types.size(); ++k) { col_offsets[k] = acc; acc += col_lengths[k]; }
        size_t body_pos = header_end;
        if (has_where) {
            if (where_col_idx == static_cast<size_t>(rowid_alias_index)) {
                std::string wval = std::to_string(static_cast<long long>(rowid_value));
                if (wval != where_value) continue;
            } else {
                if (where_col_idx >= col_offsets.size()) continue;
                size_t w_start = body_pos + col_offsets[where_col_idx];
                size_t w_len = col_lengths[where_col_idx];
                std::string wval = decodeValueToString(page, w_start, serial_types[where_col_idx], w_len);
                if (wval != where_value) continue;
            }
        }
        for (size_t j = 0; j < target_col_indices.size(); ++j) {
            size_t col_idx = target_col_indices[j];
            std::string out;
            if (static_cast<ssize_t>(col_idx) == rowid_alias_index) {
                out = std::to_string(static_cast<long long>(rowid_value));
            } else {
                size_t start = body_pos + (col_idx < col_offsets.size() ? col_offsets[col_idx] : 0);
                size_t len = (col_idx < col_lengths.size() ? col_lengths[col_idx] : 0);
                out = decodeValueToString(page, start, col_idx < serial_types.size() ? serial_types[col_idx] : 0, len);
            }
            if (j > 0) std::cout << '|';
            std::cout << out;
        }
        std::cout << std::endl;
    }
}




#endif 