// e6boot: linux / symbian menu before the desktop.
// ssm starts it in the security check state (0x33) right before ailaunch
//
// files:
//  E:\bootmenu.off or C:\bootmenu.off - disables the boot menu, boot straight to symbian
//  C:\e6boot.next - one-shot "boot linux" from the power menu, no question asked. deleted before anything else so it can't loop
//  C:\e6boot.menu - exists while the menu is up. found at boot = the last boot died in the menu, so we write C:\bootmenu.off and stay away
//  C:\e6boot.log - what happened (C: bc its always mounted this early)
//  C:\e6linux.log - the linux launcher's side

#include <e32std.h>
#include <f32file.h>
#include <w32std.h>
#include <etelmm.h>
#include <e32property.h>

_LIT(KLog, "C:\\e6boot.log");
_LIT(KLinuxLog, "C:\\e6linux.log");
_LIT(KNext, "C:\\e6boot.next");
_LIT(KGuard, "C:\\e6boot.menu");
_LIT(KOffE, "E:\\bootmenu.off");
_LIT(KOffC, "C:\\bootmenu.off");
_LIT(KLate, "E:\\linux-late");
_LIT(KEarly, "E:\\linux-early");
_LIT(KHandoffLog, "C:\\e6handoff.log");

const TUid KSelf={0xe1000090};
const TUint KLinuxKey=1; // menu -> 0x34 handoff: linux was chosen, e6bfix holds
const TUint KHoldGo=2; // us -> e6bfix: 1 = go, 2 = give up
const TUint KHoldReady=3; // e6bfix -> us: 1 = holding (ram + image + dtb in place)
const TUint32 KSidE6bfix=0xe1000024;
_LIT(KNow, "E:\\linux-now");
_LIT(KImage, "E:\\Image");
_LIT(KDtb, "E:\\e6.dtb");
_LIT(KFixC, "C:\\sys\\bin\\e6bfix_0xe1000024.exe");
_LIT(KFixZ, "Z:\\sys\\bin\\e6bfix_0xe1000024.exe");
_LIT(KOtaC, "C:\\sys\\bin\\e6ota_0xe1000095.exe");
_LIT(KOtaZ, "Z:\\sys\\bin\\e6ota_0xe1000095.exe");
const TInt KApplySecs=240; // a staged install that isn't done by then: on without it

const TInt KMenuSecs=5; // countdown, default symbian
const TInt KMenuMaxSecs=30; // even if somebody is pressing keys
const TInt KLinuxSecs=45; // e6bfix that comes back by then failed
const TInt KNetSecs=180; // give up waiting for 3.5G after that
const TInt KNetStable=5; // the state has to hold this many seconds
const TInt KNoSimStable=10; // "no sim" has to hold too, the tsy says 0 before it read the card
const TInt KNoSimGoSecs=3; // then linux on its own, any key in that time = symbian

const TUint KKeyOk=EKeyDevice3;

static RFs gFs;
static RFile gLog;
static TBool gLogOk=EFalse;
static TTime gStart;

static void L(const TDesC8& aText){
	if(!gLogOk){return;}
	TTime now;
	now.UniversalTime();
	TBuf8<24> stamp;
	stamp.Format(_L8("%6d ms "), (TInt)(now.MicroSecondsFrom(gStart).Int64()/1000));
	TInt pos=0;
	gLog.Seek(ESeekEnd, pos);
	gLog.Write(stamp);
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

static TBool OpenLog(const TDesC& aName, const TDesC8& aHead){
	TInt r=gLog.Open(gFs, aName, EFileWrite|EFileShareAny);
	TInt size=0;
	if(r==KErrNone && (gLog.Size(size)!=KErrNone || size>65536)){gLog.Close(); r=KErrGeneral;}
	if(r!=KErrNone){r=gLog.Replace(gFs, aName, EFileWrite|EFileShareAny);}
	if(r!=KErrNone){return EFalse;}
	TInt pos=0;
	gLog.Seek(ESeekEnd, pos);
	gLog.Write(_L8("==== "));
	gLog.Write(aHead);
	gLog.Write(_L8("\n"));
	return ETrue;
}

static TBool Exists(const TDesC& aName){
	TEntry e;
	return gFs.Entry(aName, e)==KErrNone;
}

static void Touch(const TDesC& aName){
	RFile f;
	if(f.Replace(gFs, aName, EFileWrite)==KErrNone){f.Close();}
}

static TInt Widest(CFont* aFont, const TDesC& aText){
	TInt w=0;
	TPtrC rest(aText);
	while(rest.Length()){
		TInt sp=rest.Locate(' ');
		if(sp<0){sp=rest.Length();}
		w=Max(w, aFont->TextWidthInPixels(rest.Left(sp)));
		rest.Set(rest.Mid(Min(sp+1, rest.Length())));
	}
	return w;
}

class CScreen{
public:
	RWsSession iWs;
	RWindowGroup iGroup;
	RWindow iWin;
	CWsScreenDevice* iDev;
	CWindowGc* iGc;
	CFont* iBig;
	CFont* iSmall;
	TSize iSize;
	TRect iBut[2];
	TRect iBut2[2];
	TInt iNBut;
	TBool iUp;

	CScreen(): iDev(NULL), iGc(NULL), iBig(NULL), iSmall(NULL), iNBut(0), iUp(EFalse){}

	TInt Open(){
		L(_L8("ws: connect\n"));
		TInt r=iWs.Connect();
		if(r!=KErrNone){Lf(_L8("ws: connect %d\n"), r); return r;}
		iGroup=RWindowGroup(iWs);
		iWin=RWindow(iWs);
		L(_L8("ws: device\n"));
		iDev=new CWsScreenDevice(iWs);
		if(!iDev || iDev->Construct()!=KErrNone){L(_L8("ws: screen device\n")); return KErrGeneral;}
		L(_L8("ws: gc\n"));
		r=iDev->CreateContext(iGc);
		if(r!=KErrNone){Lf(_L8("ws: gc %d\n"), r); return r;}
		L(_L8("ws: group\n"));
		r=iGroup.Construct(0x6b001, ETrue);
		if(r!=KErrNone){Lf(_L8("ws: group %d\n"), r); return r;}
		iGroup.SetOrdinalPosition(0, 10000);
		L(_L8("ws: window\n"));
		r=iWin.Construct(iGroup, 0x6b002);
		if(r!=KErrNone){Lf(_L8("ws: window %d\n"), r); return r;}
		iSize=iDev->SizeInPixels();
		iWin.SetExtent(TPoint(0, 0), iSize);
		iWin.SetBackgroundColor(KRgbBlack);
		iWin.Activate();
		L(_L8("ws: fonts\n"));
		// fonts may not be there this early
		TFontSpec big(_L("Nokia Sans S60"), iSize.iHeight/9);
		TFontSpec small(_L("Nokia Sans S60"), iSize.iHeight/16);
		if(iDev->GetNearestFontToDesignHeightInPixels(iBig, big)!=KErrNone){iBig=NULL;}
		if(iDev->GetNearestFontToDesignHeightInPixels(iSmall, small)!=KErrNone){iSmall=NULL;}
		Lf(_L8("ws: %dx%d fonts %d %d\n"), iSize.iWidth, iSize.iHeight, iBig!=NULL, iSmall!=NULL);
		TInt w=iSize.iWidth/3, h=iSize.iHeight/5, y=iSize.iHeight/2-h/3;
		iBut[0]=TRect(TPoint(iSize.iWidth/4-w/2, y), TSize(w, h));
		iBut[1]=TRect(TPoint(iSize.iWidth*3/4-w/2, y), TSize(w, h));
		iUp=ETrue;
		return KErrNone;
	}

	void Close(){
		if(iBig){iDev->ReleaseFont(iBig);}
		if(iSmall){iDev->ReleaseFont(iSmall);}
		delete iGc;
		iWin.Close();
		iGroup.Close();
		delete iDev;
		iWs.Close();
	}

	// wraps at spaces, centred, as many lines as the box takes. words never break:
	// one too wide for the margin takes the whole box, too wide for that goes small
	void Centre(CFont* aFont, const TDesC& aText, const TRect& aBox, TRgb aColor){
		if(!aFont || !aText.Length()){return;}
		TInt maxw=aBox.Width()*7/8;
		TInt word=Widest(aFont, aText);
		if(word>aBox.Width() && iSmall && aFont!=iSmall){aFont=iSmall; word=Widest(aFont, aText);}
		if(word>maxw){maxw=Min(word, aBox.Width());}
		TPtrC line[4];
		TInt n=0, lh=aFont->HeightInPixels()*6/5;
		TPtrC rest(aText);
		while(rest.Length() && n<4){
			TInt fit=Max(aFont->TextCount(rest, maxw), 1);
			TInt cut=rest.Length();
			if(fit<rest.Length()){
				cut=rest.Left(fit+1).LocateReverse(' ');
				if(cut<=0){cut=rest.Locate(' ');}
				if(cut<=0){cut=rest.Length();}
			}
			line[n++].Set(rest.Left(cut));
			rest.Set(rest.Mid(cut));
			while(rest.Length() && rest[0]==' '){rest.Set(rest.Mid(1));}
		}
		iGc->UseFont(aFont);
		iGc->SetPenColor(aColor);
		iGc->SetBrushStyle(CGraphicsContext::ENullBrush);
		TInt y=aBox.iTl.iY+(aBox.Height()-n*lh)/2;
		for(TInt i=0; i<n; i++, y+=lh){
			TRect r(aBox.iTl.iX, y, aBox.iBr.iX, y+lh);
			iGc->DrawText(line[i], r, lh/2+aFont->AscentInPixels()/2, CGraphicsContext::ECenter);
		}
		iGc->DiscardFont();
	}
	// "First|Second" or "Only": OK is the first, backspace the last
	void Buttons(const TDesC& aLabels){
		iNBut=0;
		if(!aLabels.Length()){return;}
		TInt w=iSize.iWidth, h=iSize.iHeight;
		TPtrC l[2];
		TInt bar=aLabels.Locate('|');
		if(bar<0){l[0].Set(aLabels); iNBut=1;}
		else{l[0].Set(aLabels.Left(bar)); l[1].Set(aLabels.Mid(bar+1)); iNBut=2;}
		TInt bw=w*2/7, bh=h/7, y=h-bh-h/16;
		for(TInt i=0; i<iNBut; i++){
			TInt cx=(iNBut==1) ? w/2 : (i==0 ? w*3/10 : w*7/10);
			TBool main=(iNBut==2 && i==0);
			iBut2[i]=TRect(TPoint(cx-bw/2, y), TSize(bw, bh));
			iGc->SetPenStyle(CGraphicsContext::ESolidPen);
			iGc->SetPenSize(TSize(2, 2));
			iGc->SetPenColor(main ? KRgbWhite : TRgb(0x80, 0x80, 0x80));
			iGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
			iGc->SetBrushColor(main ? TRgb(0x20, 0x60, 0xc0) : TRgb(0x18, 0x18, 0x18));
			iGc->DrawRect(iBut2[i]);
			Centre(iSmall, l[i], iBut2[i], KRgbWhite);
		}
	}
	// 1 = OK or the first of two buttons, 2 = backspace or the last button
	TInt Pick(const TWsEvent& aE){
		if(aE.Type()==EEventKey){
			if(aE.Key()->iRepeats){return 0;}
			TUint c=aE.Key()->iCode;
			if(c==KKeyOk || c==EKeyEnter){return 1;}
			if(c==EKeyBackspace || c==EKeyEscape || c==EKeyNo){return 2;}
			return 0;
		}
		if(aE.Type()==EEventPointer && aE.Pointer()->iType==TPointerEvent::EButton1Up){
			for(TInt i=0; i<iNBut; i++){
				if(iBut2[i].Contains(aE.Pointer()->iPosition)){return (iNBut==2 && i==0) ? 1 : 2;}
			}
		}
		return 0;
	}

	// aSel: highlighted button, aSecs: countdown (<0 = none), aMsg: a message instead of the buttons
	void Draw(TInt aSel, TInt aSecs, const TDesC& aMsg, const TDesC& aSub=KNullDesC, const TDesC& aButtons=KNullDesC){
		iWin.Invalidate();
		iWin.BeginRedraw();
		iGc->Activate(iWin);
		iGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
		iGc->SetBrushColor(KRgbBlack);
		iGc->Clear();
		TRect top(TPoint(0, iSize.iHeight/12), TSize(iSize.iWidth, iSize.iHeight/6));
		Centre(iBig, _L("rapuyama-linux"), top, TRgb(0xe0, 0xe0, 0xe0));
		if(aMsg.Length()){
			TRect mid(TPoint(0, iSize.iHeight/3), TSize(iSize.iWidth, iSize.iHeight/6));
			Centre(iSmall, aMsg, mid, KRgbWhite);
			TRect sub(TPoint(0, iSize.iHeight/2), TSize(iSize.iWidth, iSize.iHeight/6));
			Centre(iSmall, aSub, sub, TRgb(0xa0, 0xa0, 0xa0));
			Buttons(aButtons);
		}
		else{
			_LIT(KLinux, "Linux");
			_LIT(KSymbian, "Symbian");
			const TDesC* names[2]={&KLinux, &KSymbian};
			for(TInt i=0; i<2; i++){
				TBool on=(i==aSel);
				iGc->SetPenStyle(CGraphicsContext::ESolidPen);
				iGc->SetPenSize(TSize(on ? 4 : 2, on ? 4 : 2));
				iGc->SetPenColor(on ? KRgbWhite : TRgb(0x60, 0x60, 0x60));
				iGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
				iGc->SetBrushColor(on ? TRgb(0x20, 0x60, 0xc0) : TRgb(0x18, 0x18, 0x18));
				iGc->DrawRect(iBut[i]);
				Centre(iBig, *names[i], iBut[i], on ? KRgbWhite : TRgb(0x90, 0x90, 0x90));
			}
			TRect bottom(TPoint(0, iSize.iHeight*3/4), TSize(iSize.iWidth, iSize.iHeight/8));
			TBuf<48> hint;
			if(aSecs>=0){hint.Format(_L("Symbian in %d s"), aSecs);}
			else{hint.Copy(_L("OK to boot"));}
			Centre(iSmall, hint, bottom, TRgb(0xa0, 0xa0, 0xa0));
		}
		iGc->Deactivate();
		iWin.EndRedraw();
		iWs.Flush();
	}
};

// 0 = linux, 1 = symbian, <0 = timeout/error (= symbian)
static TInt Menu(CScreen& aS){
	TInt sel=1, secs=KMenuSecs, ticks=0;
	TBool counting=ETrue;
	RTimer t;
	if(t.CreateLocal()!=KErrNone){return KErrGeneral;}
	TRequestStatus es, ts;
	aS.iWs.EventReady(&es);
	t.After(ts, 1000000);
	L(_L8("menu: first draw\n"));
	aS.Draw(sel, secs, KNullDesC);
	L(_L8("menu: drawn\n"));
	TInt result=KErrTimedOut;
	for(;;){
		User::WaitForRequest(es, ts);
		if(ts!=KRequestPending){
			ticks++;
			if(counting && --secs<=0){L(_L8("menu: timeout\n")); break;}
			if(ticks>=KMenuMaxSecs){L(_L8("menu: hard timeout\n")); break;}
			aS.Draw(sel, counting ? secs : -1, KNullDesC);
			t.After(ts, 1000000);
			continue;
		}
		TWsEvent e;
		aS.iWs.GetEvent(e);
		aS.iWs.EventReady(&es);
		TInt pick=-1;
		if(e.Type()==EEventKey){
			TUint c=e.Key()->iCode;
			Lf(_L8("menu: key %x\n"), c);
			if(c==EKeyLeftArrow || c==EKeyRightArrow || c==EKeyUpArrow || c==EKeyDownArrow){sel^=1;}
			else if(c==KKeyOk || c==EKeyEnter){pick=sel;}
			counting=EFalse;
		}
		else if(e.Type()==EEventPointer && e.Pointer()->iType==TPointerEvent::EButton1Up){
			TPoint p=e.Pointer()->iPosition;
			Lf(_L8("menu: tap %d,%d\n"), p.iX, p.iY);
			for(TInt i=0; i<2; i++){
				if(aS.iBut[i].Contains(p)){pick=i;}
			}
			counting=EFalse;
		}
		else{continue;}
		if(pick>=0){result=pick; break;}
		aS.Draw(sel, -1, KNullDesC);
	}
	if(ts==KRequestPending){t.Cancel(); User::WaitForRequest(ts);}
	if(es==KRequestPending){aS.iWs.EventReadyCancel(); User::WaitForRequest(es);}
	t.Close();
	return result;
}

static void Message(CScreen* aS, const TDesC& aText){
	if(!aS || !aS->iUp){return;}
	aS->Draw(-1, -1, aText);
	User::After(3000000);
}

static TBool PayloadOk(){
	TBool image=EFalse, dtb=EFalse;
	for(TInt i=0; i<20; i++){
		image=Exists(KImage);
		dtb=Exists(KDtb);
		if(image && dtb){break;}
		User::After(250000);
	}
	Lf(_L8("linux: E:\\Image %d, E:\\e6.dtb %d\n"), image, dtb);
	return image && dtb;
}

static void Commit(){
	if(gLogOk){gLog.Flush();}
	TInt c=gFs.FinaliseDrive(EDriveC, RFs::EFinal_RW);
	TInt e=gFs.FinaliseDrive(EDriveE, RFs::EFinal_RW);
	Lf(_L8("commit: C: %d E: %d\n"), c, e);
	if(gLogOk){gLog.Flush();}
}

static void Linux(CScreen* aS){
	if(!PayloadOk()){Message(aS, _L("No E:\\Image or E:\\e6.dtb, booting Symbian")); return;}
	if(aS && aS->iUp){aS->Draw(-1, -1, _L("Starting Linux..."));}
	Commit();
	RProcess p;
	TInt r=p.Create(KFixC, _L("headless"));
	Lf(_L8("linux: create C: e6bfix=%d\n"), r);
	if(r!=KErrNone){
		r=p.Create(KFixZ, _L("headless"));
		Lf(_L8("linux: create Z: e6bfix=%d\n"), r);
	}
	if(r!=KErrNone){Message(aS, _L("No e6bfix installed, booting Symbian")); return;}
	RTimer t;
	TRequestStatus exited, timer;
	TBool timed=(t.CreateLocal()==KErrNone);
	p.Logon(exited);
	p.Resume();
	if(timed){
		t.After(timer, TTimeIntervalMicroSeconds32(KLinuxSecs*1000000));
		User::WaitForRequest(exited, timer);
	}
	else{User::WaitForRequest(exited);}
	if(exited!=KRequestPending){
		if(timed){t.Cancel(); User::WaitForRequest(timer);}
		Lf(_L8("linux: e6bfix exited type=%d reason=%d, symbian\n"), p.ExitType(), p.ExitReason());
		Message(aS, _L("Linux didn't start (E:\\boot.log), booting Symbian"));
	}
	else{
		p.LogonCancel(exited);
		User::WaitForRequest(exited);
		L(_L8("linux: e6bfix still running, letting symbian go on\n"));
	}
	if(timed){t.Close();}
	p.Close();
}

static void StartLauncher();
static TInt OpenPhone(RTelServer& aTel, RMobilePhone& aPhone);
static TInt WaitNetwork(CScreen& s);

// ---- the linux launcher (its own process, "e6boot linux") -------------------

static TBool NetReady(RMobilePhone& aPhone, TDes& aText){
	TRequestStatus s;
	RMobilePhone::TMobilePhoneRegistrationStatus reg=RMobilePhone::ERegistrationUnknown;
	aPhone.GetNetworkRegistrationStatus(s, reg);
	User::WaitForRequest(s);
	TBool registered=(s==KErrNone && (reg==RMobilePhone::ERegisteredOnHomeNetwork ||
		reg==RMobilePhone::ERegisteredRoaming));
	RMobilePhone::TMobilePhoneNetworkInfoV5 n;
	RMobilePhone::TMobilePhoneNetworkInfoV5Pckg pn(n);
	RMobilePhone::TMobilePhoneLocationAreaV1 area;
	aPhone.GetCurrentNetwork(s, pn, area);
	User::WaitForRequest(s);
	TBool wcdma=(s==KErrNone && n.iMode==RMobilePhone::ENetworkModeWcdma);
	TBool hsdpa=(s==KErrNone && n.iHsdpaAvailableIndicator);
	if(!registered){aText.Copy(_L("searching for the network"));}
	else if(!wcdma){aText.Copy(_L("registered, waiting for 3G"));}
	else if(!hsdpa){aText.Copy(_L("3G, waiting for 3.5G"));}
	else{aText.Copy(_L("3.5G"));}
	return registered && wcdma && hsdpa;
}

static TInt OpenPhone(RTelServer& aTel, RMobilePhone& aPhone){
	TInt r=aTel.Connect();
	if(r!=KErrNone){return r;}
	RTelServer::TPhoneInfo info;
	r=aTel.GetPhoneInfo(0, info);
	if(r==KErrNone){r=aPhone.Open(aTel, info.iName);}
	if(r!=KErrNone){aTel.Close();}
	return r;
}

// 0 nothing, 1 = start now, 2 = symbian
static TInt Key(CScreen& aS, TRequestStatus& aEs){
	if(aEs==KRequestPending){return 0;}
	TWsEvent e;
	aS.iWs.GetEvent(e);
	aS.iWs.EventReady(&aEs);
	if(e.Type()==EEventFocusLost){L(_L8("focus lost\n"));}
	TInt k=aS.Pick(e);
	if(k){Lf(_L8("pick %d\n"), k);}
	return k;
}

static TInt WaitNetwork(CScreen& s){
	TRequestStatus es;
	s.iWs.EventReady(&es);
	RTelServer tel;
	RMobilePhone phone;
	TBool open=EFalse, go=EFalse, cancel=EFalse;
	TInt stable=0, nosim=0;
	TBuf<48> text, last;
	for(TInt sec=0; sec<KNetSecs && !go && !cancel; sec++){
		if(!open){
			TInt r=OpenPhone(tel, phone);
			if(r==KErrNone){open=ETrue; Lf(_L8("net: etel up after %d s\n"), sec);}
			text.Copy(_L("waiting for the phone stack"));
		}
		TBool ready=open && NetReady(phone, text);
		stable=ready ? stable+1 : 0;

		TUint32 icc=1;
		if(open && phone.GetIccAccessCaps(icc)==KErrNone && icc==0){
			nosim++;
			text.Copy(_L("no SIM card"));
		}
		else{nosim=0;}
		if(text!=last){
			TBuf8<48> t8;
			t8.Copy(text);
			Lf(_L8("net: %d s %S\n"), sec, &t8);
			last=text;
		}
		s.Draw(-1, -1, _L("Starting Linux..."), text, _L("Start now|Symbian"));
		go=(stable>=KNetStable);
		if(nosim>=KNoSimStable){break;}
		for(TInt i=0; i<10 && !go && !cancel; i++){
			User::After(100000);
			TInt k=Key(s, es);
			if(k==1){L(_L8("net: OK, starting now\n")); go=ETrue;}
			else if(k==2){cancel=ETrue;}
		}
	}
	if(open){phone.Close(); tel.Close();}
	if(!go && !cancel && nosim>=KNoSimStable){
		L(_L8("net: no SIM, going\n"));
		go=ETrue;
		for(TInt t=KNoSimGoSecs*10; t>0; t--){
			if(t%10==0){
				TBuf<48> sub;
				sub.Format(_L("Linux in %d s"), t/10);
				s.Draw(-1, -1, _L("No SIM card"), sub, _L("Start now|Symbian"));
			}
			User::After(100000);
			TInt k=Key(s, es);
			if(k==1){break;}
			if(k==2){go=EFalse; cancel=ETrue; break;}
		}
	}
	if(es==KRequestPending){s.iWs.EventReadyCancel(); User::WaitForRequest(es);}
	if(cancel){L(_L8("net: cancelled\n")); return 0;}
	if(!go){
		L(_L8("net: no 3.5G, giving up\n"));
		Message(&s, _L("No 3.5G network, staying in Symbian"));
		return 0;
	}
	L(_L8("net: ready\n"));
	return 1;
}

static void LinuxMain(){
	L(_L8("launcher: start\n"));
	CScreen s;
	if(s.Open()!=KErrNone){L(_L8("launcher: no screen\n")); return;}
	s.Draw(-1, -1, _L("Starting Linux..."), _L("waiting for Symbian"));
	if(WaitNetwork(s)){Linux(&s);}
	s.Close();
}

static void StartLinux(){
	if(Exists(KEarly)){
		L(_L8("linux: early handoff (0x33)\n"));
		Linux(NULL);
		return;
	}
	if(Exists(KLate)){StartLauncher(); return;}
	const TSecurityPolicy own(TSecureId(KSelf.iUid));
	const TSecurityPolicy anyone(TSecurityPolicy::EAlwaysPass);
	const TSecurityPolicy fix=TSecurityPolicy(TSecureId(KSidE6bfix));
	TInt r=RProperty::Define(KHoldGo, RProperty::EInt, anyone, own);
	if(r==KErrNone || r==KErrAlreadyExists){r=RProperty::Define(KHoldReady, RProperty::EInt, own, fix);}
	if(r==KErrNone || r==KErrAlreadyExists){r=RProperty::Define(KLinuxKey, RProperty::EInt, own, own);}
	RProperty::Set(KSelf, KHoldGo, 0);
	RProperty::Set(KSelf, KHoldReady, 0);
	Lf(_L8("linux: properties %d\n"), r);
	if(r!=KErrNone && r!=KErrAlreadyExists){return;}
	RProcess p;
	r=p.Create(KFixC, _L("headless hold"));
	if(r!=KErrNone){r=p.Create(KFixZ, _L("headless hold"));}
	Lf(_L8("linux: e6bfix hold create %d\n"), r);
	if(r!=KErrNone){return;}
	TRequestStatus exited;
	p.Logon(exited);
	p.Resume();
	TInt ready=0;
	for(TInt i=0; i<150 && exited==KRequestPending; i++){
		RProperty::Get(KSelf, KHoldReady, ready);
		if(ready==1){break;}
		User::After(200000);
	}
	if(ready==1){
		RProperty::Set(KSelf, KLinuxKey, 1);
		L(_L8("linux: e6bfix holding, handoff at 0x34\n"));
		p.LogonCancel(exited);
		User::WaitForRequest(exited);
	}
	else{
		if(exited==KRequestPending){
			RProperty::Set(KSelf, KHoldGo, 2);
		}
		User::WaitForRequest(exited);
		Lf(_L8("linux: e6bfix didn't get to hold, exit %d %d (E:\\boot.log), symbian\n"),
			p.ExitType(), p.ExitReason());
	}
	p.Close();
}

static void HandoffMain(){
	TInt v=0;
	TInt r=RProperty::Get(KSelf, KLinuxKey, v);
	RProperty::Delete(KLinuxKey); // one shot, whatever happens next
	Lf(_L8("handoff: property %d value %d\n"), r, v);
	if(r!=KErrNone || v!=1){return;}
	CScreen s;
	if(s.Open()==KErrNone){s.Draw(-1, -1, _L("Starting Linux..."));}
	if(!Exists(KNow)){
		RProcess::Rendezvous(KErrNone);
		if(!s.iUp || !WaitNetwork(s)){
			RProperty::Set(KSelf, KHoldGo, 2); // e6bfix frees its 32 mb and leaves
			L(_L8("handoff: not going, e6bfix told to give up\n"));
			s.Close();
			return;
		}
	}
	// go. e6bfix jumps, symbian is gone. if we're still here 30 s later it failed
	L(_L8("handoff: go\n"));
	Commit();
	TInt rg=RProperty::Set(KSelf, KHoldGo, 1);
	Lf(_L8("handoff: go set (%d)\n"), rg);
	User::After(30000000);
	L(_L8("handoff: still alive, linux didn't start (E:\\boot.log)\n"));
	s.Close();
}

static void StartLauncher(){
	RProcess me, p;
	TInt r=p.Create(me.FileName(), _L("linux"));
	Lf(_L8("launcher: create %d\n"), r);
	if(r==KErrNone){p.Resume(); p.Close();}
}

static TInt gChoice=KErrGeneral;
static TBool gLinuxOk=EFalse;

static TInt MenuThread(TAny*){
	// wserv's client side uses the cleanup stack (E32USER-CBase 69 without one)
	CTrapCleanup* tc=CTrapCleanup::New();
	if(!tc){return KErrNoMemory;}
	CScreen s;
	if(s.Open()==KErrNone){
		gChoice=Menu(s);
		if(gChoice==0){
			gLinuxOk=PayloadOk();
			if(!gLinuxOk){Message(&s, _L("No E:\\Image or E:\\e6.dtb, booting Symbian"));}
		}
	}
	s.Close();
	delete tc;
	return KErrNone;
}

static void ApplyStaged(){
	TDriveList drives;
	if(gFs.DriveList(drives)!=KErrNone){return;}
	TBool staged=EFalse;
	for(TInt d=EDriveD; d<EDriveZ && !staged; d++){
		if(d==EDriveE || !drives[d]){continue;}
		TBuf<24> m;
		m.Format(_L("%c:\\e6ota\\manifest"), 'A'+d);
		staged=Exists(m);
	}
	if(!staged){return;}
	RProcess p;
	TInt r=p.Create(KOtaC, _L("apply"));
	if(r!=KErrNone){r=p.Create(KOtaZ, _L("apply"));}
	Lf(_L8("staged update: e6ota apply %d\n"), r);
	if(r!=KErrNone){return;}
	TRequestStatus done, ts;
	RTimer t;
	t.CreateLocal();
	p.Logon(done);
	p.Resume();
	t.After(ts, TTimeIntervalMicroSeconds32(KApplySecs*1000000));
	User::WaitForRequest(done, ts);
	if(done==KRequestPending){
		L(_L8("staged update: still running, going on without it\n"));
		p.LogonCancel(done);
		User::WaitForRequest(done);
	}
	else{
		t.Cancel();
		User::WaitForRequest(ts);
		Lf(_L8("staged update: e6ota exit %d %d (C:\\e6ota.log)\n"), p.ExitType(), p.ExitReason());
	}
	t.Close();
	p.Close();
}

static void Run(){
	if(Exists(KGuard)){
		L(_L8("e6boot.menu left over: no menu this boot\n"));
		gFs.Delete(KGuard);
		return;
	}
	ApplyStaged();
	if(gFs.Delete(KNext)==KErrNone){
		L(_L8("e6boot.next: linux requested\n"));
		if(Exists(KOffC) || Exists(KOffE)){L(_L8("but bootmenu.off, symbian\n")); return;}
		if(PayloadOk()){StartLinux();}
		return;
	}
	if(Exists(KOffC) || Exists(KOffE)){L(_L8("bootmenu.off, symbian\n")); return;}

	Touch(KGuard);
	RThread th;
	TInt r=th.Create(_L("e6menu"), MenuThread, 0x4000, NULL, NULL);
	if(r!=KErrNone){Lf(_L8("menu thread %d\n"), r); gFs.Delete(KGuard); return;}
	TRequestStatus done, ts;
	RTimer t;
	t.CreateLocal();
	th.Logon(done);
	th.Resume();
	t.After(ts, TTimeIntervalMicroSeconds32((KMenuMaxSecs+5)*1000000));
	User::WaitForRequest(done, ts);
	if(done==KRequestPending){
		L(_L8("menu thread hung, killing it\n"));
		th.Kill(KErrTimedOut);
		User::WaitForRequest(done);
	}
	else{t.Cancel(); User::WaitForRequest(ts);}
	t.Close();
	TBuf8<16> cat;
	cat.Copy(th.ExitCategory());
	Lf(_L8("menu thread: exit %d %S %d\n"), th.ExitType(), &cat, th.ExitReason());
	th.Close();
	gFs.Delete(KGuard);
	TInt choice=(gChoice==0 && gLinuxOk) ? 0 : 1;
	Lf(_L8("choice %d\n"), gChoice);
	if(choice==0){StartLinux();}
}

GLDEF_C TInt E32Main(){
	gStart.UniversalTime();
	TBuf<16> cmd;
	if(User::CommandLineLength()<=cmd.MaxLength()){User::CommandLine(cmd);}
	if(cmd==_L("handoff")){
		CTrapCleanup* tc=CTrapCleanup::New();
		if(gFs.Connect()==KErrNone){
			gLogOk=OpenLog(KHandoffLog, _L8("handoff"));
			HandoffMain();
			L(_L8("handoff: done, rendezvous\n"));
			if(gLogOk){gLog.Close();}
			gFs.Close();
		}
		delete tc;
		RProcess::Rendezvous(KErrNone);
		return KErrNone;
	}
	if(cmd==_L("commit")){
		// diagnostics: just the drive commit the jumps do (C:\\e6handoff.log)
		if(gFs.Connect()==KErrNone){
			gLogOk=OpenLog(KHandoffLog, _L8("commit"));
			Commit();
			if(gLogOk){gLog.Close();}
			gFs.Close();
		}
		return KErrNone;
	}
	if(cmd==_L("linux")){
		CTrapCleanup* tc=CTrapCleanup::New();
		if(gFs.Connect()==KErrNone){
			gLogOk=OpenLog(KLinuxLog, _L8("launcher"));
			LinuxMain();
			if(gLogOk){gLog.Close();}
			gFs.Close();
		}
		delete tc;
		return KErrNone;
	}
	if(gFs.Connect()==KErrNone){
		gFs.ShareAuto(); // the menu thread logs too
		gLogOk=OpenLog(KLog, _L8("boot"));
		Lf(_L8("e6boot 2, creator %08x\n"), User::CreatorSecureId().iId);
		Run();
		L(_L8("done, rendezvous\n"));
		if(gLogOk){gLog.Close();}
		gFs.Close();
	}
	RProcess::Rendezvous(KErrNone);
	return KErrNone;
}
