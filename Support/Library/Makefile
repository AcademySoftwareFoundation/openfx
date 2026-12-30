CXXFLAGS = -g -I../../include -I../include 

default : libOfxSupport.a

# One ar over all the objects: archive-member rules (libOfxSupport.a(x.o))
# run one ar per member on the same archive, which make -j breaks.
OBJECTS = ofxsMultiThread.o \
	ofxsInteract.o \
	ofxsProperty.o \
	ofxsLog.o \
	ofxsCore.o \
	ofxsPropertyValidation.o \
	ofxsImageEffect.o \
	ofxsParams.o

libOfxSupport.a : $(OBJECTS)
	rm -f $@
	$(AR) $(ARFLAGS) $@ $(OBJECTS)
	ranlib $@

.PHONY : clean
clean :
	rm -f libOfxSupport.a $(OBJECTS)
