// Single translation unit that compiles the stb single-header libraries (public domain / MIT,
// Sean Barrett et al., installed through vcpkg). Every other file includes the headers only.
#define STB_IMAGE_IMPLEMENTATION
#define STBI_FAILURE_USERMSG
#include <stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

#define STB_DXT_IMPLEMENTATION
#include <stb_dxt.h>
