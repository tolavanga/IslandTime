CXX = x86_64-w64-mingw32-g++
WINDRES = x86_64-w64-mingw32-windres
CXXFLAGS = -std=c++17 -Os -Wall -Wextra -Wno-missing-field-initializers -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -ffunction-sections -fdata-sections
LIBS = -lgdiplus -lgdi32 -luser32 -lwtsapi32 -lshell32 -lversion -lcomdlg32 -ladvapi32 -lole32 -loleaut32 -luuid -lruntimeobject -luiautomationcore -lshcore -ldwmapi -lwinmm -lmfplat -lmfreadwrite -lmfuuid
Island.exe: island.cpp history.hpp storage.hpp media.hpp platform.hpp notifications.hpp paint.hpp layer.hpp prompt.hpp capture.hpp recording.hpp Island.res.o
	$(CXX) $(CXXFLAGS) -municode -mwindows -static -s -Wl,--gc-sections island.cpp Island.res.o $(LIBS) -o $@
Island.res.o: Island.rc Island.manifest Island.ico
	$(WINDRES) -i Island.rc -o $@

.PHONY: test
test:
	g++ -std=c++17 -Wall -Wextra history_test.cpp -o history_test
	./history_test
