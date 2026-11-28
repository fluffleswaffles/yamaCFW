#include <e32std.h>
#include <f32file.h>
#include <w32std.h>
#include <fbs.h>

_LIT(KLog, "C:\\mbmtest.log");
_LIT(KMbm, "E:\\Startup.mbm");
const TInt KMaxFrames=64;
const TInt KFrameUs=100000;

static RFs gFs;
static RFile gLog;

static void L(const TDesC8& aText){
	TInt pos=0;
	gLog.Seek(ESeekEnd, pos);
	gLog.Write(aText);
	gLog.Flush();
}

static void Lf(TRefByValue<const TDesC8> aFmt, ...){
	VA_LIST list;
	VA_START(list, aFmt);
	TBuf8<160> line;
	line.AppendFormatList(aFmt, list);
	VA_END(list);
	L(line);
}

GLDEF_C TInt E32Main(){
	CTrapCleanup* tc=CTrapCleanup::New();
	if(gFs.Connect()!=KErrNone){return KErrGeneral;}
	if(gLog.Replace(gFs, KLog, EFileWrite|EFileShareAny)!=KErrNone){gFs.Close(); return KErrGeneral;}
	L(_L8("mbmtest 1\n"));
	TInt r=RFbsSession::Connect();
	Lf(_L8("fbs connect %d\n"), r);
	CFbsBitmap* frame[KMaxFrames];
	TInt n=0;
	for(; r==KErrNone && n<KMaxFrames; n++){
		frame[n]=new CFbsBitmap;
		if(!frame[n]){L(_L8("no memory\n")); break;}
		TInt lr=frame[n]->Load(KMbm, n, EFalse);
		if(lr!=KErrNone){
			// past the last frame: KErrEof / KErrNotFound
			Lf(_L8("frame %d: load %d\n"), n, lr);
			delete frame[n];
			break;
		}
		TSize s=frame[n]->SizeInPixels();
		Lf(_L8("frame %d: %dx%d mode %d compressed %d\n"), n, s.iWidth, s.iHeight,
			frame[n]->DisplayMode(), frame[n]->IsCompressedInRAM());
	}
	Lf(_L8("%d frames\n"), n);

	RWsSession ws;
	if(n>0 && ws.Connect()==KErrNone){
		RWindowGroup group(ws);
		RWindow win(ws);
		CWsScreenDevice* dev=new CWsScreenDevice(ws);
		CWindowGc* gc=NULL;
		if(dev && dev->Construct()==KErrNone && dev->CreateContext(gc)==KErrNone &&
				group.Construct(0x6b101, ETrue)==KErrNone && win.Construct(group, 0x6b102)==KErrNone){
			group.SetOrdinalPosition(0);
			win.SetExtent(TPoint(0, 0), dev->SizeInPixels());
			win.SetBackgroundColor(KRgbBlack);
			win.Activate();
			for(TInt pass=0; pass<2; pass++){
				for(TInt i=0; i<n; i++){
					win.Invalidate();
					win.BeginRedraw();
					gc->Activate(win);
					gc->BitBlt(TPoint(0, 0), frame[i]);
					gc->Deactivate();
					win.EndRedraw();
					ws.Flush();
					User::After(KFrameUs);
				}
			}
			User::After(1000000);
			L(_L8("played\n"));
		}
		else{L(_L8("no window\n"));}
		delete gc;
		win.Close();
		group.Close();
		delete dev;
		ws.Close();
	}
	for(TInt i=0; i<n; i++){delete frame[i];}
	if(r==KErrNone){RFbsSession::Disconnect();}
	L(_L8("done\n"));
	gLog.Close();
	gFs.Close();
	delete tc;
	return KErrNone;
}
