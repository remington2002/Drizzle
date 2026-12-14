cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../components")

# L'adresse du maitre ne doit pas etre ecrite dans le depot : c'est une adresse
# privee, et un kit vendu n'en a pas. Elle se passe a la compilation :
#
#     DRIZZLE_MAITRE=192.168.1.50 ./idf.bat "<projet>" build
#
# La valeur ne vit que dans le binaire local, jamais dans un fichier suivi par
# git. A defaut, le noeud doit decouvrir son maitre sur le reseau : c'est le
# trou a combler, pas une configuration a la main chez le client.
#
# Cette definition est posee ici, au niveau du projet, et non dans
# main/CMakeLists.txt : le fichier d'un composant est aussi lu par le script de
# resolution des dependances, ou seules les fonctions d'IDF existent.
if(DEFINED ENV{DRIZZLE_MAITRE} AND NOT "$ENV{DRIZZLE_MAITRE}" STREQUAL "")
    add_compile_definitions(DRIZZLE_MAITRE="$ENV{DRIZZLE_MAITRE}")
    message(STATUS "adresse du maitre : $ENV{DRIZZLE_MAITRE}")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(arrosage_node)
