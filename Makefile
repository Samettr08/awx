CXX_WIN     := x86_64-w64-mingw32-g++
WINDRES     := x86_64-w64-mingw32-windres
OBJDUMP     := x86_64-w64-mingw32-objdump
CXX_HOST    := g++

CXXFLAGS    := -std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter -Iinclude -DUNICODE -D_UNICODE
LDFLAGS_DLL := -shared -static-libgcc -static-libstdc++ -Wl,--kill-at
LDFLAGS_EXE := -mwindows -municode -static -static-libgcc -static-libstdc++

BIN         := build/bin
OBJ         := build/obj

.PHONY: all dlls test clean

all: dlls $(BIN)/setupAwx.exe

dlls: $(BIN)/mks.dll $(BIN)/winva.dll $(BIN)/win.dll $(BIN)/kks.dll $(BIN)/hook.dll

$(BIN)/mks.dll: src/mks/mks.cpp include/awx_common.h include/mks_api.h
	@mkdir -p $(BIN) $(OBJ)
	$(CXX_WIN) $(CXXFLAGS) $< -o $@ $(LDFLAGS_DLL) -Wl,--out-implib,$(OBJ)/libmks.a -lole32 -lshell32

$(BIN)/winva.dll: src/winva/winva.cpp include/awx_common.h include/winva_api.h $(BIN)/mks.dll
	@mkdir -p $(BIN) $(OBJ)
	$(CXX_WIN) $(CXXFLAGS) $< -o $@ $(LDFLAGS_DLL) -Wl,--out-implib,$(OBJ)/libwinva.a -L$(OBJ) -lmks -ldwmapi -lgdi32 -luser32

$(BIN)/win.dll: src/win/win.cpp include/awx_common.h include/win_api.h $(BIN)/mks.dll $(BIN)/winva.dll
	@mkdir -p $(BIN) $(OBJ)
	$(CXX_WIN) $(CXXFLAGS) $< -o $@ $(LDFLAGS_DLL) -Wl,--out-implib,$(OBJ)/libwin.a -L$(OBJ) -lmks -lwinva -ldwmapi -lgdi32 -luser32

$(BIN)/kks.dll: src/kks/kks.cpp include/awx_common.h include/kks_api.h $(BIN)/mks.dll $(BIN)/winva.dll
	@mkdir -p $(BIN) $(OBJ)
	$(CXX_WIN) $(CXXFLAGS) $< -o $@ $(LDFLAGS_DLL) -Wl,--out-implib,$(OBJ)/libkks.a -L$(OBJ) -lmks -lwinva -lgdiplus -lgdi32 -luser32 -ldwmapi

$(BIN)/hook.dll: src/hook/hook.cpp include/awx_common.h include/hook_api.h $(BIN)/mks.dll
	@mkdir -p $(BIN) $(OBJ)
	$(CXX_WIN) $(CXXFLAGS) $< -o $@ $(LDFLAGS_DLL) -Wl,--out-implib,$(OBJ)/libhook.a -L$(OBJ) -lmks -luser32 -ladvapi32

$(OBJ)/awx_res.o: src/setup/awx.rc src/setup/app.manifest dlls
	@mkdir -p $(OBJ)
	$(WINDRES) -Isrc/setup -I$(BIN) $< -o $@

$(BIN)/setupAwx.exe: src/setup/setupAwx.cpp $(OBJ)/awx_res.o include/awx_common.h
	@mkdir -p $(BIN) $(OBJ)
	$(CXX_WIN) $(CXXFLAGS) $< $(OBJ)/awx_res.o -o $@ $(LDFLAGS_EXE) -lcomctl32 -lshell32 -lole32 -luser32 -lgdi32 -ldwmapi -ladvapi32

test: tests/test_config.cpp include/awx_common.h
	@mkdir -p build
	$(CXX_HOST) -std=c++20 -O2 -Wall -Iinclude $< -o build/test_config
	./build/test_config

clean:
	rm -rf build
