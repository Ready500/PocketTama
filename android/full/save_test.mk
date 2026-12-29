include Makefile.Release
android-save-check:
	@$(CXX) $(CXXFLAGS) $(INCPATH) -c ../android/full/save_test.cpp -o release/save_test.o
	@$(CXX) $(LFLAGS) -o release/save_test.exe release/save_test.o $(filter-out release/qt_smoke.o,$(OBJECTS)) $(LIBS)
	@release/save_test.exe ../build-firmware/fw_tg14_en_v53_2012_04_30_iDLE.bin
