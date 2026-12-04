/* Implementações das bibliotecas de cabeçalho único usadas pela engine. */
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO_FALLBACK
#include <stb_image.h>

/* Ogg Vorbis (sons e músicas). Sem stdio: a engine lê o arquivo e passa a memória. */
#define STB_VORBIS_NO_STDIO
#include <stb_vorbis.c>
