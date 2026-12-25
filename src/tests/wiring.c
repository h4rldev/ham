/***********************************/

#include <assert.h>

#include <htils/basictypes.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libswresample/swresample.h>
#include <pipewire/pipewire.h>

/***********************************/

int main(void) {
  assert(avformat_version() > 0);
  assert(avcodec_version() > 0);
  assert(avutil_version() > 0);
  assert(swresample_version() > 0);

  pw_init(null, null);
  assert(pw_get_library_version() != null);
  pw_deinit();
  return 0;
}
