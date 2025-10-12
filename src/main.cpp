#include <cstring>
#include <iostream>
#include <fstream>

int main(int argc, char* argv[]) {
    // Flush after every std::cout / std::cerr
    std::cout << std::unitbuf;
    std::cerr << std::unitbuf;

    // You can use print statements as follows for debugging, they'll be visible when running tests.
    std::cerr << "Logs from your program will appear here" << std::endl;

    if (argc != 3) {
        std::cerr << "Expected two arguments" << std::endl;
        return 1;
    }

    std::string database_file_path = argv[1];
    std::string command = argv[2];
    if (command == ".dbinfo") {
        std::ifstream database_file(database_file_path, std::ios::binary);
        if (!database_file) {
            std::cerr << "Failed to open the database file" << std::endl;
            return 1;
        }

         //The page size for a database file is determined by the 2-byte integer located at
         // an offset of 16 bytes from the beginning of the database file.
        
         database_file.seekg(16);  
        
        char buffer[2];
        database_file.read(buffer, 2);
        
        unsigned short page_size = (static_cast<unsigned char>(buffer[1]) | (static_cast<unsigned char>(buffer[0]) << 8));
        
        std::cout << "database page size: " << page_size << std::endl;

        database_file.seekg(100 + 3) ; 
        database_file.read(buffer , 2) ; 
        unsigned short tables_num = (static_cast<unsigned char>(buffer[1]) | (static_cast<unsigned char>(buffer[0]) << 8));
        std::cout << "number of tables: " << tables_num << std::endl ;
    }else if(command == ".tables"){
        std::ifstream database_file(database_file_path, std::ios::binary);
        if (!database_file) {
            std::cerr << "Failed to open the database file" << std::endl;
            return 1;
        }

        database_file.seekg(100 + 3) ; 
        char buffer[2];
        database_file.read(buffer , 2) ; 
        unsigned short tables_num = (static_cast<unsigned char>(buffer[1]) | (static_cast<unsigned char>(buffer[0]) << 8));
        
        for(int i = 0 ; i < tables_num ; i++){
            // Each entry in the table schema starts with a 1-byte type identifier, followed by a null-terminated string representing the table name.
            char type_identifier;
            database_file.read(&type_identifier, 1);
            
            std::string table_name;
            char ch;
            while (database_file.get(ch) && ch != '\0') {
                table_name += ch;
            }
            
            std::cout << table_name << std::endl;
            
            // Skip the rest of the entry (assuming fixed size for simplicity)
            database_file.seekg(31 - table_name.size(), std::ios::cur);
        }
    } else {
        std::cerr << "Unknown command: " << command << std::endl;
        return 1;
    }

    return 0;
}
