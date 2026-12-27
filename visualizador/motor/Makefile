CXX ?= c++
RENDER_CFLAGS ?= $(shell pkg-config --cflags egl gl libpulse libprojectM)
RENDER_LIBS ?= $(shell pkg-config --libs egl gl libpulse libprojectM) -ljpeg

projectm-renderer: renderer.cc
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(RENDER_CFLAGS) -std=c++17 -O2 -Wall -Wextra -Werror -o $@ $< $(LDFLAGS) $(RENDER_LIBS)
