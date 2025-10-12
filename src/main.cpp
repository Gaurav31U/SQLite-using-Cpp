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
#include "util.hpp"

int main(int argc, char* argv[]) {
    std::cout << std::unitbuf;
    std::cerr << std::unitbuf;
    std::cerr << "Logs from your program will appear here" << std::endl;
    if (argc != 3) {
        std::cerr << "Expected two arguments" << std::endl;
        return 1;
    }
    std::string database_file_path = argv[1];
    std::string command = argv[2];
    std::string command_upper = to_upper(command);
    if (command == ".dbinfo") {
        std::ifstream database_file(database_file_path, std::ios::binary);
        if (!database_file) {
            std::cerr << "Failed to open the database file" << std::endl;
            return 1;
        }
        database_file.seekg(16);
        char buffer[2];
        database_file.read(buffer, 2);
        unsigned short page_size = (static_cast<unsigned char>(buffer[1]) | (static_cast<unsigned char>(buffer[0]) << 8));
        std::cout << "database page size: " << page_size << std::endl;
        database_file.seekg(100 + 3);
        char cell_count_bytes[2];
        database_file.read(cell_count_bytes, 2);
        unsigned short number_of_tables = (static_cast<unsigned char>(cell_count_bytes[1]) |
                                           (static_cast<unsigned char>(cell_count_bytes[0]) << 8));
        std::cout << "number of tables: " << number_of_tables << std::endl;
    } else if (command == ".tables") {
        std::ifstream database_file(database_file_path, std::ios::binary);
        if (!database_file) {
            std::cerr << "Failed to open the database file" << std::endl;
            return 1;
        }
        database_file.seekg(16);
        char ps_bytes[2];
        database_file.read(ps_bytes, 2);
        unsigned short page_size = (static_cast<unsigned char>(ps_bytes[1]) | (static_cast<unsigned char>(ps_bytes[0]) << 8));
        database_file.seekg(0);
        std::vector<unsigned char> page(page_size);
        database_file.read(reinterpret_cast<char*>(page.data()), page.size());
        unsigned char flags = page[100];
        size_t btree_header_size = (flags == 0x0D) ? 8 : ((flags == 0x05) ? 12 : 8);
        unsigned short num_cells = static_cast<unsigned short>((page[100 + 3] << 8) | page[100 + 4]);
        size_t cell_ptr_array_offset = 100 + btree_header_size;
        std::vector<std::string> table_names;
        table_names.reserve(num_cells);
        for (unsigned short i = 0; i < num_cells; ++i) {
            size_t ptr_pos = cell_ptr_array_offset + (i * 2);
            unsigned short cell_offset = static_cast<unsigned short>((page[ptr_pos] << 8) | page[ptr_pos + 1]);
            size_t p = cell_offset;
            auto pr = readVarint(page, p);
            p += pr.second;
            pr = readVarint(page, p);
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
            size_t body_pos = header_end;
            size_t target_index = 2;
            size_t body_offset = 0;
            for (size_t col_index = 0; col_index < target_index && col_index < serial_types.size(); ++col_index) {
                body_offset += serialTypePayloadLength(serial_types[col_index]);
            }
            uint64_t tbl_name_serial_type = (target_index < serial_types.size()) ? serial_types[target_index] : 0;
            size_t tbl_name_len = serialTypePayloadLength(tbl_name_serial_type);
            std::string tbl_name;
            tbl_name.reserve(tbl_name_len);
            size_t tbl_name_start = body_pos + body_offset;
            for (size_t j = 0; j < tbl_name_len; ++j) {
                tbl_name.push_back(static_cast<char>(page[tbl_name_start + j]));
            }
            table_names.push_back(tbl_name);
        }
        for (size_t i = 0; i < table_names.size(); ++i) {
            if (i > 0) std::cout << " ";
            std::cout << table_names[i];
        }
        std::cout << std::endl;
    } else if (command_upper.rfind("SELECT", 0) == 0) {
        std::vector<std::string> tokens;
        {
            std::string cur;
            for (char c : command) {
                if (std::isspace(static_cast<unsigned char>(c))) {
                    if (!cur.empty()) { tokens.push_back(cur); cur.clear(); }
                } else {
                    cur.push_back(c);
                }
            }
            if (!cur.empty()) tokens.push_back(cur);
        }
        if (tokens.size() < 4) {
            std::cout << std::endl;
            return 0;
        }
        size_t from_index = std::string::npos;
        for (size_t i = 0; i < tokens.size(); ++i) {
            if (to_upper(tokens[i]) == "FROM") { from_index = i; break; }
        }
        if (from_index == std::string::npos || from_index >= tokens.size() - 1) {
            std::cout << std::endl;
            return 0;
        }
        std::string select_list_str;
        for (size_t i = 1; i < from_index; ++i) {
            if (!select_list_str.empty()) select_list_str.push_back(' ');
            select_list_str += tokens[i];
        }
        std::vector<std::string> select_cols_upper;
        {
            std::string cur;
            for (char c : select_list_str) {
                if (c == ',') {
                    std::string part = trim(cur);
                    if (!part.empty()) select_cols_upper.push_back(to_upper(part));
                    cur.clear();
                } else {
                    cur.push_back(c);
                }
            }
            std::string last = trim(cur);
            if (!last.empty()) select_cols_upper.push_back(to_upper(last));
        }
        std::string table_name = rstrip_semicolon(tokens[from_index + 1]);
        bool has_where = false;
        std::string where_col_upper;
        std::string where_value;
        size_t where_pos_ci = to_upper(command).find("WHERE");
        if (where_pos_ci != std::string::npos) {
            size_t i2 = where_pos_ci + 5;
            while (i2 < command.size() && std::isspace(static_cast<unsigned char>(command[i2]))) ++i2;
            size_t col_start = i2;
            while (i2 < command.size() && command[i2] != '=' && !std::isspace(static_cast<unsigned char>(command[i2]))) ++i2;
            std::string col_tok = command.substr(col_start, i2 - col_start);
            while (i2 < command.size() && std::isspace(static_cast<unsigned char>(command[i2]))) ++i2;
            if (i2 < command.size() && command[i2] == '=') ++i2;
            while (i2 < command.size() && std::isspace(static_cast<unsigned char>(command[i2]))) ++i2;
            std::string val_tok;
            if (i2 < command.size() && (command[i2] == '\'' || command[i2] == '"')) {
                char q = command[i2++];
                size_t start = i2;
                while (i2 < command.size() && command[i2] != q) ++i2;
                val_tok = command.substr(start, i2 - start);
            } else {
                size_t start = i2;
                while (i2 < command.size() && !std::isspace(static_cast<unsigned char>(command[i2])) && command[i2] != ';') ++i2;
                val_tok = command.substr(start, i2 - start);
            }
            where_col_upper = to_upper(col_tok);
            where_value = val_tok;
            has_where = true;
        }
        bool is_count = (select_cols_upper.size() == 1 && select_cols_upper[0] == "COUNT(*)");
        std::ifstream database_file(database_file_path, std::ios::binary);
        if (!database_file) {
            std::cerr << "Failed to open the database file" << std::endl;
            return 1;
        }
        database_file.seekg(16);
        char ps_bytes[2];
        database_file.read(ps_bytes, 2);
        unsigned short page_size = (static_cast<unsigned char>(ps_bytes[1]) | (static_cast<unsigned char>(ps_bytes[0]) << 8));
        database_file.seekg(0);
        std::vector<unsigned char> schema_page(page_size);
        database_file.read(reinterpret_cast<char*>(schema_page.data()), schema_page.size());
        unsigned char flags = schema_page[100];
        size_t btree_header_size = (flags == 0x0D) ? 8 : ((flags == 0x05) ? 12 : 8);
        unsigned short num_cells = static_cast<unsigned short>((schema_page[100 + 3] << 8) | schema_page[100 + 4]);
        size_t cell_ptr_array_offset = 100 + btree_header_size;
        uint64_t table_rootpage = 0;
        std::string create_sql;
        for (unsigned short i = 0; i < num_cells; ++i) {
            size_t ptr_pos = cell_ptr_array_offset + (i * 2);
            unsigned short cell_offset = static_cast<unsigned short>((schema_page[ptr_pos] << 8) | schema_page[ptr_pos + 1]);
            size_t p = cell_offset;
            auto pr = readVarint(schema_page, p);
            p += pr.second;
            pr = readVarint(schema_page, p);
            p += pr.second;
            size_t record_start = p;
            pr = readVarint(schema_page, record_start);
            uint64_t header_size = pr.first;
            size_t header_size_len = pr.second;
            size_t header_varints_pos = record_start + header_size_len;
            size_t header_end = record_start + static_cast<size_t>(header_size);
            std::vector<uint64_t> serial_types;
            size_t hp = header_varints_pos;
            while (hp < header_end) {
                auto stp = readVarint(schema_page, hp);
                serial_types.push_back(stp.first);
                hp += stp.second;
            }
            size_t body_pos = header_end;
            size_t type_index = 0;
            size_t name_index = 1;
            size_t tbl_index = 2;
            size_t root_index = 3;
            size_t sql_index = 4;
            size_t off = 0;
            for (size_t col_index = 0; col_index < type_index && col_index < serial_types.size(); ++col_index) off += serialTypePayloadLength(serial_types[col_index]);
            size_t type_len = serialTypePayloadLength(serial_types.size() > type_index ? serial_types[type_index] : 0);
            std::string typ;
            typ.reserve(type_len);
            size_t type_start = body_pos + off;
            for (size_t j = 0; j < type_len; ++j) typ.push_back(static_cast<char>(schema_page[type_start + j]));
            off = 0;
            for (size_t col_index = 0; col_index < tbl_index && col_index < serial_types.size(); ++col_index) off += serialTypePayloadLength(serial_types[col_index]);
            size_t tbl_len = serialTypePayloadLength(serial_types.size() > tbl_index ? serial_types[tbl_index] : 0);
            std::string tbl;
            tbl.reserve(tbl_len);
            size_t tbl_start = body_pos + off;
            for (size_t j = 0; j < tbl_len; ++j) tbl.push_back(static_cast<char>(schema_page[tbl_start + j]));
            if (to_upper(typ) == "TABLE" && tbl == table_name) {
                size_t off2 = 0;
                for (size_t col_index = 0; col_index < root_index && col_index < serial_types.size(); ++col_index) off2 += serialTypePayloadLength(serial_types[col_index]);
                size_t root_len = serialTypePayloadLength(serial_types.size() > root_index ? serial_types[root_index] : 0);
                size_t root_start = body_pos + off2;
                uint64_t root_val = 0;
                for (size_t j = 0; j < root_len; ++j) root_val = (root_val << 8) | schema_page[root_start + j];
                table_rootpage = root_val;
                size_t off3 = 0;
                for (size_t col_index = 0; col_index < sql_index && col_index < serial_types.size(); ++col_index) off3 += serialTypePayloadLength(serial_types[col_index]);
                size_t sql_len = serialTypePayloadLength(serial_types.size() > sql_index ? serial_types[sql_index] : 0);
                size_t sql_start = body_pos + off3;
                create_sql.clear();
                create_sql.reserve(sql_len);
                for (size_t j = 0; j < sql_len; ++j) create_sql.push_back(static_cast<char>(schema_page[sql_start + j]));
            }
        }
        if (table_rootpage == 0) {
            if (is_count) { std::cout << 0 << std::endl; } else { std::cout << std::endl; }
            return 0;
        }
        if (is_count) {
            std::vector<unsigned char> table_page(page_size);
            std::streamoff root_offset = static_cast<std::streamoff>((table_rootpage - 1) * static_cast<uint64_t>(page_size));
            database_file.seekg(root_offset);
            database_file.read(reinterpret_cast<char*>(table_page.data()), table_page.size());
            size_t page_header_offset = (table_rootpage == 1 ? 100 : 0);
            unsigned short row_count = static_cast<unsigned short>((table_page[page_header_offset + 3] << 8) | table_page[page_header_offset + 4]);
            std::cout << row_count << std::endl;
            return 0;
        }
        std::vector<std::string> column_names;
        std::vector<std::string> column_defs_upper;
        {
            std::string sql = create_sql;
            size_t lpar = sql.find('(');
            size_t rpar = sql.rfind(')');
            if (lpar != std::string::npos && rpar != std::string::npos && rpar > lpar) {
                std::string cols = sql.substr(lpar + 1, rpar - lpar - 1);
                std::string cur;
                int paren_depth = 0;
                for (char c : cols) {
                    if (c == '(') { ++paren_depth; cur.push_back(c); }
                    else if (c == ')') { --paren_depth; cur.push_back(c); }
                    else if (c == ',' && paren_depth == 0) {
                        std::string part = trim(cur);
                        if (!part.empty()) {
                            size_t sp = part.find_first_of(" \t\r\n");
                            column_names.push_back(to_upper(trim(sp == std::string::npos ? part : part.substr(0, sp))));
                            column_defs_upper.push_back(to_upper(part));
                        }
                        cur.clear();
                    } else {
                        cur.push_back(c);
                    }
                }
                std::string last = trim(cur);
                if (!last.empty()) {
                    size_t sp = last.find_first_of(" \t\r\n");
                    column_names.push_back(to_upper(trim(sp == std::string::npos ? last : last.substr(0, sp))));
                    column_defs_upper.push_back(to_upper(last));
                }
            }
        }
        ssize_t rowid_alias_index = -1;
        for (size_t i = 0; i < column_defs_upper.size(); ++i) {
            const std::string& def = column_defs_upper[i];
            if (def.find("PRIMARY KEY") != std::string::npos && (def.find("INTEGER") != std::string::npos || def.find(" INT") != std::string::npos)) {
                rowid_alias_index = static_cast<ssize_t>(i);
                break;
            }
        }
        std::vector<size_t> target_col_indices;
        target_col_indices.reserve(select_cols_upper.size());
        for (std::string col : select_cols_upper) {
            if (!col.empty() && (col.front() == '"' || col.front() == '\'' || col.front() == '`')) {
                if (col.size() >= 2) {
                    col = col.substr(1, col.size() - 2);
                    col = to_upper(col);
                }
            }
            size_t idx = std::string::npos;
            for (size_t i = 0; i < column_names.size(); ++i) {
                if (column_names[i] == col) { idx = i; break; }
            }
            if (idx == std::string::npos) {
                std::cout << std::endl;
                return 0;
            }
            target_col_indices.push_back(idx);
        }
        size_t where_col_idx = std::string::npos;
        if (has_where) {
            for (size_t i = 0; i < column_names.size(); ++i) {
                if (column_names[i] == where_col_upper) { where_col_idx = i; break; }
            }
            if (where_col_idx == std::string::npos) {
                return 0;
            }
        }
        uint64_t index_rootpage = 0;
        size_t index_col_count = 0;
        for (unsigned short i = 0; i < num_cells; ++i) {
            size_t ptr_pos = cell_ptr_array_offset + (i * 2);
            unsigned short cell_offset = static_cast<unsigned short>((schema_page[ptr_pos] << 8) | schema_page[ptr_pos + 1]);
            size_t p = cell_offset;
            auto pr = readVarint(schema_page, p);
            p += pr.second;
            pr = readVarint(schema_page, p);
            p += pr.second;
            size_t record_start = p;
            pr = readVarint(schema_page, record_start);
            uint64_t header_size = pr.first;
            size_t header_size_len = pr.second;
            size_t header_varints_pos = record_start + header_size_len;
            size_t header_end = record_start + static_cast<size_t>(header_size);
            std::vector<uint64_t> serial_types;
            size_t hp = header_varints_pos;
            while (hp < header_end) {
                auto stp = readVarint(schema_page, hp);
                serial_types.push_back(stp.first);
                hp += stp.second;
            }
            size_t body_pos = record_start + header_size;
            size_t type_index = 0;
            size_t name_index = 1;
            size_t tbl_index = 2;
            size_t root_index = 3;
            size_t sql_index = 4;
            size_t off0 = 0;
            for (size_t col_index = 0; col_index < type_index && col_index < serial_types.size(); ++col_index) off0 += serialTypePayloadLength(serial_types[col_index]);
            size_t type_len = serialTypePayloadLength(serial_types.size() > type_index ? serial_types[type_index] : 0);
            std::string typ;
            typ.reserve(type_len);
            size_t type_start = body_pos + off0;
            for (size_t j = 0; j < type_len; ++j) typ.push_back(static_cast<char>(schema_page[type_start + j]));
            off0 = 0;
            for (size_t col_index = 0; col_index < tbl_index && col_index < serial_types.size(); ++col_index) off0 += serialTypePayloadLength(serial_types[col_index]);
            size_t tbl_len = serialTypePayloadLength(serial_types.size() > tbl_index ? serial_types[tbl_index] : 0);
            std::string tbl2;
            tbl2.reserve(tbl_len);
            size_t tbl_start2 = body_pos + off0;
            for (size_t j = 0; j < tbl_len; ++j) tbl2.push_back(static_cast<char>(schema_page[tbl_start2 + j]));
            if (to_upper(typ) == "INDEX" && tbl2 == table_name) {
                size_t off3 = 0;
                for (size_t col_index = 0; col_index < sql_index && col_index < serial_types.size(); ++col_index) off3 += serialTypePayloadLength(serial_types[col_index]);
                size_t sql_len = serialTypePayloadLength(serial_types.size() > sql_index ? serial_types[sql_index] : 0);
                size_t sql_start = body_pos + off3;
                std::string idx_sql;
                idx_sql.reserve(sql_len);
                for (size_t j = 0; j < sql_len; ++j) idx_sql.push_back(static_cast<char>(schema_page[sql_start + j]));
                std::string idx_upper = to_upper(idx_sql);
                size_t on_pos = idx_upper.find(" ON ");
                size_t lpar = idx_upper.find('(', on_pos == std::string::npos ? 0 : on_pos);
                size_t rpar = idx_upper.find(')', lpar == std::string::npos ? 0 : lpar);
                if (lpar != std::string::npos && rpar != std::string::npos && rpar > lpar) {
                    std::string cols = idx_upper.substr(lpar + 1, rpar - lpar - 1);
                    std::vector<std::string> idx_cols;
                    std::string curc;
                    for (char c : cols) {
                        if (c == ',') {
                            std::string part = trim(curc);
                            if (!part.empty()) {
                                size_t sp = part.find_first_of(" \t\r\n");
                                idx_cols.push_back(trim(sp == std::string::npos ? part : part.substr(0, sp)));
                            }
                            curc.clear();
                        } else {
                            curc.push_back(c);
                        }
                    }
                    std::string lastc = trim(curc);
                    if (!lastc.empty()) {
                        size_t sp = lastc.find_first_of(" \t\r\n");
                        idx_cols.push_back(trim(sp == std::string::npos ? lastc : lastc.substr(0, sp)));
                    }
                    if (!idx_cols.empty() && idx_cols[0] == where_col_upper) {
                        size_t offr = 0;
                        for (size_t col_index = 0; col_index < root_index && col_index < serial_types.size(); ++col_index) offr += serialTypePayloadLength(serial_types[col_index]);
                        size_t root_len = serialTypePayloadLength(serial_types.size() > root_index ? serial_types[root_index] : 0);
                        size_t root_start = body_pos + offr;
                        uint64_t root_val = 0;
                        for (size_t j = 0; j < root_len; ++j) root_val = (root_val << 8) | schema_page[root_start + j];
                        index_rootpage = root_val;
                        index_col_count = idx_cols.size();
                        break;
                    }
                }
            }
        }
        if (has_where && index_rootpage != 0) {
            std::vector<uint64_t> rowids;
            rowids.reserve(1000);

            // Efficient targeted index search - only traverse relevant parts of B-tree
            std::function<void(uint32_t)> searchIndexForValue;
            searchIndexForValue = [&](uint32_t page_number) {
                const auto& page = getPage(database_file, page_size, page_number);
                size_t header_off = headerOffsetFor(page_number);
                unsigned char pflags = page[header_off + 0];
                
                if (pflags == 0x02) {
                    // Interior index page - find relevant children to search
                    uint16_t num_cells = readBE16(page, header_off + 3);
                    size_t cell_ptr = header_off + 12;
                    
                    std::vector<uint32_t> children_to_search;
                    
                    for (uint16_t i = 0; i < num_cells; ++i) {
                        uint16_t cell_off = readBE16(page, cell_ptr + i * 2);
                        uint32_t left_child = readBE32(page, cell_off);
                        
                        // Read the key for this cell
                        size_t p = cell_off + 4;
                        auto pr = readVarint(page, p);
                        p += pr.second;
                        size_t rec_start = p;
                        pr = readVarint(page, rec_start);
                        uint64_t hsize = pr.first;
                        size_t hlen = pr.second;
                        size_t hpos = rec_start + hlen;
                        size_t hend = rec_start + static_cast<size_t>(hsize);
                        std::vector<uint64_t> st;
                        size_t hp = hpos;
                        while (hp < hend && st.size() < 2) { 
                            auto t = readVarint(page, hp); 
                            st.push_back(t.first); 
                            hp += t.second; 
                        }
                        size_t bpos = hend;
                        size_t first_len = st.empty() ? 0 : serialTypePayloadLength(st[0]);
                        std::string key_val(reinterpret_cast<const char*>(&page[bpos]), first_len);
                        
                        // If our target could be in this left child
                        if (where_value <= key_val) {
                            children_to_search.push_back(left_child);
                        }
                        
                        // If target is less than this key, no need to check further
                        if (where_value < key_val) {
                            break;
                        }
                    }
                    
                    // If we haven't found a key > target, check rightmost child
                    if (children_to_search.empty()) {
                        uint32_t right_child = readBE32(page, header_off + 8);
                        if (right_child != 0) {
                            children_to_search.push_back(right_child);
                        }
                    }
                    
                    // Search identified children (avoid invalid page numbers)
                    for (uint32_t child : children_to_search) {
                        if (child > 0 && child != page_number) {
                            searchIndexForValue(child);
                        }
                    }
                    
                } else if (pflags == 0x0A) {
                    // Leaf page - collect matching entries
                    uint16_t num_cells = readBE16(page, header_off + 3);
                    size_t cell_ptr = header_off + 8;
                    
                    for (uint16_t i = 0; i < num_cells; ++i) {
                        uint16_t cell_off = readBE16(page, cell_ptr + i * 2);
                        size_t p = cell_off;
                        auto pr = readVarint(page, p);
                        p += pr.second;
                        size_t rec_start = p;
                        pr = readVarint(page, rec_start);
                        uint64_t hsize = pr.first;
                        size_t hlen = pr.second;
                        size_t hpos = rec_start + hlen;
                        size_t hend = rec_start + static_cast<size_t>(hsize);
                        std::vector<uint64_t> st;
                        size_t hp = hpos;
                        while (hp < hend) { 
                            auto t = readVarint(page, hp); 
                            st.push_back(t.first); 
                            hp += t.second; 
                        }
                        size_t bpos = hend;
                        size_t first_len = st.empty() ? 0 : serialTypePayloadLength(st[0]);
                        std::string first_val(reinterpret_cast<const char*>(&page[bpos]), first_len);
                        
                        if (first_val == where_value) {
                            size_t rowid_pos = bpos + first_len;
                            if (st.size() > 1) {
                                uint64_t rowid_serial = st[1];
                                size_t rowid_len = serialTypePayloadLength(rowid_serial);
                                std::string rowid_str = decodeValueToString(page, rowid_pos, rowid_serial, rowid_len);
                                uint64_t rowid_value = static_cast<uint64_t>(std::stoll(rowid_str));
                                rowids.push_back(rowid_value);
                            } else {
                                auto rv = readVarint(page, rowid_pos);
                                rowids.push_back(rv.first);
                            }
                        }
                    }
                }
            };
            
            searchIndexForValue(static_cast<uint32_t>(index_rootpage));
            if (rowids.empty()) return 0;
            
            // Sort and remove duplicates
            std::sort(rowids.begin(), rowids.end());
            rowids.erase(std::unique(rowids.begin(), rowids.end()), rowids.end());
            
            // Fetch each row by its rowid from the main table
            for (uint64_t rowid : rowids) {
                fetchRowByRowId(database_file, page_size, static_cast<uint32_t>(table_rootpage), rowid, target_col_indices, rowid_alias_index);
            }
            return 0;
        }
        traverseTableBtree(database_file, page_size, static_cast<uint32_t>(table_rootpage), column_names, target_col_indices, has_where, where_col_idx, where_value, rowid_alias_index);
    }
    return 0;
}