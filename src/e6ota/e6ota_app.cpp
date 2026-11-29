// e6ota: "Linux update". checks the server in E:\e6ota.url, downloads the signed
// Image + e6.dtb (+ the e6bfix pair, through e6bfixup) and installs them.
// "apply": installs what e6-update staged on the card

#include <e32std.h>
#include <f32file.h>
#include <w32std.h>
#include <es_sock.h>
#include <in_sock.h>
#include "e6ota.h"

// the build's server (ota/server.url)
extern "C" const char e6ota_url[];

_LIT(KLog, "C:\\e6ota.log");
_LIT(KUrlFile, "E:\\e6ota.url");
_LIT(KNewDir, "E:\\e6ota\\new\\");
_LIT(KInstalled, "E:\\e6ota\\installed");
_LIT(KStaged, "?:\\e6ota\\");
_LIT(KCfwVersion, "Z:\\resource\\e6cfw.version");
_LIT(KBfixup, "e6bfixup_0xe1000096.exe");


const TInt KNetSecs=60;
const TInt KStallSecs=8;
const TInt KStuckTries=4;
const TInt KRecvBuf=4096;
const TInt KAskSecs=60;
const TInt KChunk=0x10000;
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
	TBuf8<200> line;
	line.AppendFormatList(aFmt, list);
	VA_END(list);
	L(line);
}

static TBool OpenLog(const TDesC8& aHead){
	TInt r=gLog.Open(gFs, KLog, EFileWrite|EFileShareAny);
	TInt size=0;
	if(r==KErrNone && (gLog.Size(size)!=KErrNone || size>65536)){gLog.Close(); r=KErrGeneral;}
	if(r!=KErrNone){r=gLog.Replace(gFs, KLog, EFileWrite|EFileShareAny);}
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

class CUi{
public:
	RWsSession iWs;
	RWindowGroup iGroup;
	RWindow iWin;
	CWsScreenDevice* iDev;
	CWindowGc* iGc;
	CFont* iBig;
	CFont* iSmall;
	TSize iSize;
	TBool iUp;
	TRequestStatus iEs;
	TRect iBut2[2];
	TInt iNBut;
	CUi(): iDev(NULL), iGc(NULL), iBig(NULL), iSmall(NULL), iUp(EFalse), iNBut(0){}
	TInt Open(TBool aFront){
		TInt r=iWs.Connect();
		if(r!=KErrNone){return r;}
		iGroup=RWindowGroup(iWs);
		iWin=RWindow(iWs);
		iDev=new CWsScreenDevice(iWs);
		if(!iDev || iDev->Construct()!=KErrNone){return KErrGeneral;}
		r=iDev->CreateContext(iGc);
		if(r==KErrNone){r=iGroup.Construct(0x6b201, ETrue);}
		if(r==KErrNone){
			if(aFront){iGroup.SetOrdinalPosition(0, 10000);}
			else{iGroup.SetOrdinalPosition(0);}
			r=iWin.Construct(iGroup, 0x6b202);
		}
		if(r!=KErrNone){return r;}
		iSize=iDev->SizeInPixels();
		iWin.SetExtent(TPoint(0, 0), iSize);
		iWin.SetBackgroundColor(KRgbBlack);
		iWin.Activate();
		TFontSpec big(_L("Nokia Sans S60"), iSize.iHeight/11);
		TFontSpec small(_L("Nokia Sans S60"), iSize.iHeight/17);
		if(iDev->GetNearestFontToDesignHeightInPixels(iBig, big)!=KErrNone){iBig=NULL;}
		if(iDev->GetNearestFontToDesignHeightInPixels(iSmall, small)!=KErrNone){iSmall=NULL;}
		iWs.EventReady(&iEs);
		iUp=ETrue;
		return KErrNone;
	}
	void Close(){
		if(iUp && iEs==KRequestPending){iWs.EventReadyCancel(); User::WaitForRequest(iEs);}
		if(iBig){iDev->ReleaseFont(iBig);}
		if(iSmall){iDev->ReleaseFont(iSmall);}
		delete iGc;
		iWin.Close();
		iGroup.Close();
		delete iDev;
		iWs.Close();
		iUp=EFalse;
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
	void Draw(const TDesC& aMsg, const TDesC& aSub, TInt aPercent, const TDesC& aButtons){
		if(!iUp){return;}
		TInt w=iSize.iWidth, h=iSize.iHeight;
		iWin.Invalidate();
		iWin.BeginRedraw();
		iGc->Activate(iWin);
		iGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
		iGc->SetBrushColor(KRgbBlack);
		iGc->Clear();
		Centre(iBig, _L("Linux update"), TRect(TPoint(0, h/16), TSize(w, h/7)), TRgb(0xe0, 0xe0, 0xe0));
		Centre(iSmall, aMsg, TRect(TPoint(0, h/4), TSize(w, h/6)), KRgbWhite);
		Centre(iSmall, aSub, TRect(TPoint(0, h/4+h/6), TSize(w, h/6)), TRgb(0xa0, 0xa0, 0xa0));
		if(aPercent>=0){
			TRect bar(TPoint(w/8, h*7/12), TSize(w*3/4, h/18));
			iGc->SetPenStyle(CGraphicsContext::ESolidPen);
			iGc->SetPenSize(TSize(2, 2));
			iGc->SetPenColor(TRgb(0x60, 0x60, 0x60));
			// Centre() leaves the brush empty
			iGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
			iGc->SetBrushColor(TRgb(0x18, 0x18, 0x18));
			iGc->DrawRect(bar);
			TRect done(bar.iTl, TSize(bar.Width()*Min(aPercent, 100)/100, bar.Height()));
			iGc->SetPenStyle(CGraphicsContext::ENullPen);
			iGc->SetBrushColor(TRgb(0x20, 0x60, 0xc0));
			if(done.Width()>0){iGc->DrawRect(done);}
		}
		Buttons(aButtons);
		iGc->Deactivate();
		iWin.EndRedraw();
		iWs.Flush();
	}
	TInt Key(){
		if(!iUp || iEs==KRequestPending){return 0;}
		TWsEvent e;
		iWs.GetEvent(e);
		iWs.EventReady(&iEs);
		return Pick(e);
	}
	TInt WaitKey(TInt aSecs){
		for(TInt i=0; i<aSecs*10; i++){
			TInt k=Key();
			if(k){return k;}
			User::After(100000);
		}
		return 0;
	}
	void Say(const TDesC& aMsg, const TDesC& aSub, TInt aSecs){
		Draw(aMsg, aSub, -1, _L("Exit"));
		WaitKey(aSecs);
	}
};

static void Show16(TDes& aOut, const TDesC8& aIn){
	aOut.Copy(aIn.Left(aOut.MaxLength()));
}

static TUint64 ReadSerial(const TDesC& aName){
	RFile f;
	TUint64 v=0;
	if(f.Open(gFs, aName, EFileRead|EFileShareReadersOnly)==KErrNone){
		TBuf8<24> b;
		TInt64 n=0;
		if(f.Read(b)==KErrNone){
			TLex8 lex(b);
			if(lex.Val(n)==KErrNone && n>0){v=(TUint64)n;}
		}
		f.Close();
	}
	return v;
}

static TInt WriteSerial(const TDesC& aName, TUint64 aSerial){
	gFs.MkDirAll(aName);
	RFile f;
	TInt r=f.Replace(gFs, aName, EFileWrite);
	if(r!=KErrNone){return r;}
	TBuf8<24> b;
	b.Num(aSerial);
	b.Append('\n');
	r=f.Write(b);
	f.Close();
	return r;
}

static TInt ReadSmall(const TDesC& aName, TDes8& aOut){
	RFile f;
	TInt r=f.Open(gFs, aName, EFileRead|EFileShareReadersOnly);
	if(r!=KErrNone){return r;}
	TInt size=0;
	r=f.Size(size);
	if(r==KErrNone && size>aOut.MaxLength()){r=KErrTooBig;}
	if(r==KErrNone){r=f.Read(aOut);}
	f.Close();
	return r;
}

static TInt HashFile(const TDesC& aName, TUint8* aBuf, unsigned char aSha[64],
		TInt64& aSize, CUi& aUi, const TDesC& aMsg, TInt64 aDone, TInt64 aTotal){
	RFile f;
	TInt r=f.Open(gFs, aName, EFileRead|EFileShareReadersOnly);
	if(r!=KErrNone){return r;}
	struct e6ota_sha512 c;
	e6ota_sha512_init(&c);
	aSize=0;
	TInt last=-1;
	for(;;){
		TPtr8 p(aBuf, KChunk);
		r=f.Read(p);
		if(r!=KErrNone || p.Length()==0){break;}
		e6ota_sha512_update(&c, p.Ptr(), p.Length());
		aSize+=p.Length();
		TInt pc=aTotal ? (TInt)((aDone+aSize)*100/aTotal) : 0;
		if(pc!=last){aUi.Draw(aMsg, KNullDesC, pc, KNullDesC); last=pc;}
	}
	f.Close();
	e6ota_sha512_final(&c, aSha);
	return r;
}

static TInt WriteSmall(const TDesC& aName, const TDesC8& aData){
	RFile f;
	TInt r=f.Replace(gFs, aName, EFileWrite);
	if(r!=KErrNone){return r;}
	r=f.Write(aData);
	if(r==KErrNone){r=f.Flush();}
	f.Close();
	return r;
}

static TInt RunBfixup(const TDesC& aArgs){
	RProcess p;
	TInt r=p.Create(KBfixup, aArgs);
	if(r!=KErrNone){Lf(_L8("bfixup: create %d\n"), r); return r;}
	TRequestStatus st;
	p.Logon(st);
	p.Resume();
	User::WaitForRequest(st);
	r=(p.ExitType()==EExitKill) ? p.ExitReason() : KErrDied;
	p.Close();
	return r;
}

// the e6bfix pair first: when it fails, nothing changes
static TInt Install(const struct e6ota_manifest& aM, const TDesC8& aText){
	TBool boot=EFalse;
	for(TInt i=0; i<aM.nfiles; i++){boot|=e6ota_file_boot(&aM.file[i]);}
	if(boot){
		TBuf<48> mp(KNewDir);
		mp.Append(_L("manifest.2"));
		TInt r=WriteSmall(mp, aText);
		TBuf<48> args(_L("install "));
		args.Append(KNewDir);
		if(r==KErrNone){r=RunBfixup(args);}
		Lf(_L8("install e6bfix: %d\n"), r);
		if(r!=KErrNone){return r;}
		gFs.Delete(mp);
	}
	for(TInt i=0; i<aM.nfiles; i++){
		if(e6ota_file_boot(&aM.file[i])){
			TBuf<64> nw, name;
			name.Copy(TPtrC8((const TUint8*)aM.file[i].name));
			nw.Format(_L("%S%S"), &KNewDir(), &name);
			gFs.Delete(nw);
			continue;
		}
		TBuf<64> name, cur, old, nw;
		name.Copy(TPtrC8((const TUint8*)aM.file[i].name));
		cur.Format(_L("E:\\%S"), &name);
		old.Format(_L("E:\\%S.old"), &name);
		nw.Format(_L("%S%S"), &KNewDir(), &name);
		gFs.Delete(old);
		TInt r=Exists(cur) ? gFs.Rename(cur, old) : KErrNone;
		if(r==KErrNone){r=gFs.Rename(nw, cur);}
		TBuf8<64> n8;
		n8.Copy(name);
		Lf(_L8("install %S: %d\n"), &n8, r);
		if(r!=KErrNone){return r;}
	}
	TInt r=WriteSerial(KInstalled, aM.serial);
	// e6-update reads it from the card, linux never reads E:
	TDriveList drives;
	if(gFs.DriveList(drives)==KErrNone){
		for(TInt d=EDriveD; d<EDriveZ; d++){
			TDriveInfo di;
			if(d==EDriveE || !drives[d] || gFs.Drive(di, d)!=KErrNone){continue;}
			if(!(di.iDriveAtt & KDriveAttRemovable) || di.iType==EMediaNotPresent){continue;}
			TBuf<32> card;
			card.Format(_L("%c:\\e6ota\\installed"), 'A'+d);
			WriteSerial(card, aM.serial);
			// e6-update: this cfw takes manifest.2
			card.Format(_L("%c:\\e6ota\\format"), 'A'+d);
			WriteSerial(card, 2);
		}
	}
	gFs.FinaliseDrive(EDriveE, RFs::EFinal_RW);
	return r;
}

class TUrl{
public:
	TBuf8<128> iHost;
	TInt iPort;
	TBuf8<256> iPath;
	TInt Parse(const TDesC8& aUrl){
		TPtrC8 u(aUrl);
		_LIT8(KHttp, "http://");
		if(u.Left(KHttp().Length()).CompareF(KHttp)!=0){return KErrNotSupported;}
		u.Set(u.Mid(KHttp().Length()));
		TInt slash=u.Locate('/');
		TPtrC8 hp(slash<0 ? u : u.Left(slash));
		iPath.Copy(slash<0 ? _L8("/") : u.Mid(slash).Left(iPath.MaxLength()-1));
		if(iPath[iPath.Length()-1]!='/'){iPath.Append('/');}
		TInt colon=hp.Locate(':');
		iPort=80;
		if(colon>=0){
			TLex8 lex(hp.Mid(colon+1));
			if(lex.Val(iPort)!=KErrNone || iPort<1 || iPort>65535){return KErrArgument;}
			hp.Set(hp.Left(colon));
		}
		if(hp.Length()<1 || hp.Length()>iHost.MaxLength()){return KErrArgument;}
		iHost.Copy(hp);
		return KErrNone;
	}
};

// the abstract base's vtable wants it (like symins)
extern "C" void __cxa_pure_virtual(){User::Invariant();}

class MSink{
public:
	virtual TInt Data(const TDesC8& aData)=0;
};

class TNet{
public:
	RSocketServ iSs;
	RConnection iConn;
	TBool iOpen;
	TSockAddr iAddr;
	TUrl iUrl;
	TNet(): iOpen(EFalse){}
	TInt Open(const TUrl& aUrl){
		iUrl=aUrl;
		TInt r=iSs.Connect();
		if(r!=KErrNone){return r;}
		r=iConn.Open(iSs);
		if(r!=KErrNone){iSs.Close(); return r;}
		iOpen=ETrue;
		r=iConn.Start();
		Lf(_L8("net: connection %d\n"), r);
		if(r!=KErrNone){return r;}
		RHostResolver hr;
		r=hr.Open(iSs, KAfInet, KProtocolInetUdp, iConn);
		if(r!=KErrNone){return r;}
		TBuf<128> host;
		host.Copy(iUrl.iHost);
		TNameEntry entry;
		r=hr.GetByName(host, entry);
		hr.Close();
		Lf(_L8("net: dns %S %d\n"), &iUrl.iHost, r);
		if(r!=KErrNone){return r;}
		iAddr=entry().iAddr;
		iAddr.SetPort(iUrl.iPort);
		return KErrNone;
	}
	void Close(){
		if(iOpen){iConn.Close(); iSs.Close(); iOpen=EFalse;}
	}
	// after a stall the e6's wlan stays dead for minutes: bring the link down and up
	TInt Reopen(){
		TInt r=iOpen ? iConn.Stop() : KErrNone;
		Lf(_L8("net: stop %d\n"), r);
		Close();
		User::After(2000000);
		TUrl u=iUrl;
		return Open(u);
	}
	static TInt Wait(TRequestStatus& aStatus, RSocket& aSock, TInt aWhat, TInt aSecs=KNetSecs){
		RTimer t;
		if(t.CreateLocal()!=KErrNone){User::WaitForRequest(aStatus); return aStatus.Int();}
		TRequestStatus ts;
		t.After(ts, TTimeIntervalMicroSeconds32(aSecs*1000000));
		User::WaitForRequest(aStatus, ts);
		TInt r;
		if(aStatus==KRequestPending){
			if(aWhat==0){aSock.CancelConnect();}
			else if(aWhat==1){aSock.CancelWrite();}
			else{aSock.CancelRecv();}
			User::WaitForRequest(aStatus);
			r=KErrTimedOut;
		}
		else{
			t.Cancel();
			User::WaitForRequest(ts);
			r=aStatus.Int();
		}
		t.Close();
		return r;
	}
	TInt Get(const TDesC8& aRel, TInt64 aFrom, TInt64 aLength, MSink& aSink){
		RSocket s;
		TInt r=s.Open(iSs, KAfInet, KSockStream, KProtocolInetTcp, iConn);
		if(r!=KErrNone){return r;}
		// the e6's wlan stalls on a fast stream: a small window keeps the server slow
		TInt rb=s.SetOpt(KSORecvBuf, KSOLSocket, KRecvBuf);
		TRequestStatus st;
		s.Connect(iAddr, st);
		r=Wait(st, s, 0);
		Lf(_L8("http: connect %d (rcvbuf %d)\n"), r, rb);
		HBufC8* req=HBufC8::New(512+aRel.Length());
		if(r==KErrNone && !req){r=KErrNoMemory;}
		if(r==KErrNone){
			TPtr8 q=req->Des();
			// 1.0: no chunked bodies, the server closes when it's done
			q.Format(_L8("GET %S%S HTTP/1.0\r\nHost: %S\r\nUser-Agent: e6ota/1\r\n"),
				&iUrl.iPath, &aRel, &iUrl.iHost);
			if(aFrom>0){q.AppendFormat(_L8("Range: bytes=%Ld-\r\n"), aFrom);}
			q.Append(_L8("\r\n"));
			s.Write(q, st);
			r=Wait(st, s, 1);
		}
		User::Free(req);
		HBufC8* buf=(r==KErrNone) ? HBufC8::New(KChunk) : NULL;
		if(r==KErrNone && !buf){r=KErrNoMemory;}
		TBuf8<2048> head;
		TBool inBody=EFalse;
		TInt64 got=0;
		while(r==KErrNone){
			TPtr8 p=buf->Des();
			TSockXfrLength len;
			s.RecvOneOrMore(p, 0, st, len);
			// some routes freeze a connection mid-body: the caller resumes on a new one
			r=Wait(st, s, 2, inBody ? KStallSecs : KNetSecs);
			if(r==KErrEof){r=KErrNone; break;}
			if(r!=KErrNone){break;}
			TPtrC8 data(p);
			if(!inBody){
				TInt room=head.MaxLength()-head.Length();
				head.Append(data.Left(room));
				TInt end=head.Find(_L8("\r\n\r\n"));
				if(end<0){
					if(head.Length()==head.MaxLength()){r=KErrCorrupt;}
					continue;
				}
				TInt code=0;
				if(head.Length()>12 && head.Left(5)==_L8("HTTP/")){
					TLex8 lex(head.Mid(9, 3));
					lex.Val(code);
				}
				Lf(_L8("http: %S from %Ld: %d\n"), &aRel, aFrom, code);
				if(aFrom>0 && code==200){r=KErrNotSupported; break;}
				if(code!=(aFrom>0 ? 206 : 200)){r=(code==416) ? KErrOverflow : KErrNotFound; break;}
				inBody=ETrue;
				TInt used=data.Length()-(head.Length()-(end+4));
				data.Set(data.Mid(used));
			}
			if(data.Length()){
				got+=data.Length();
				if(aLength>=0 && got>aLength){r=KErrOverflow; break;}
				r=aSink.Data(data);
			}
		}
		if(r==KErrNone && !inBody){r=KErrCorrupt;}
		if(r==KErrNone && aLength>=0 && got!=aLength){r=KErrEof;}
		Lf(_L8("http: %S got %Ld: %d\n"), &aRel, got, r);
		User::Free(buf);
		s.Close();
		return r;
	}
};

class TBufSink : public MSink{
public:
	TDes8& iBuf;
	TBufSink(TDes8& aBuf): iBuf(aBuf){}
	TInt Data(const TDesC8& aData){
		if(iBuf.Length()+aData.Length()>iBuf.MaxLength()){return KErrTooBig;}
		iBuf.Append(aData);
		return KErrNone;
	}
};

class TFileSink : public MSink{
public:
	RFile& iFile;
	CUi& iUi;
	TInt64 iDone;
	TInt64 iTotal;
	TInt iLast;
	const TDesC& iMsg;
	TFileSink(RFile& aFile, CUi& aUi, TInt64 aDone, TInt64 aTotal, const TDesC& aMsg):
		iFile(aFile), iUi(aUi), iDone(aDone), iTotal(aTotal), iLast(-1), iMsg(aMsg){}
	TInt Data(const TDesC8& aData){
		TInt r=iFile.Write(aData);
		if(r!=KErrNone){return r;}
		iDone+=aData.Length();
		TInt pc=iTotal ? (TInt)(iDone*100/iTotal) : 0;
		if(pc!=iLast){
			TBuf<32> sub;
			sub.Format(_L("%d of %d MB, %d%%"), (TInt)(iDone>>20), (TInt)(iTotal>>20), pc);
			iUi.Draw(iMsg, sub, pc, _L("Stop"));
			iLast=pc;
		}
		return iUi.Key()==2 ? KErrCancel : KErrNone;
	}
};

static void UpdateMain(){
	CUi ui;
	if(ui.Open(EFalse)!=KErrNone){L(_L8("no screen\n")); return;}
	HBufC8* url8=HBufC8::New(256);
	TUint8* chunk=(TUint8*)User::Alloc(KChunk);
	HBufC8* text=HBufC8::New(E6OTA_MAX_MANIFEST);
	if(!url8 || !chunk || !text){ui.Say(_L("Out of memory"), KNullDesC, 10); ui.Close(); return;}
	TPtr8 url=url8->Des();
	if(ReadSmall(KUrlFile, url)!=KErrNone){url.Copy(TPtrC8((const TUint8*)e6ota_url));}
	url.TrimAll();
	TUrl u;
	TNet net;
	TBuf<64> sub;
	TBuf<96> msg;
	struct e6ota_manifest m;
	TInt r=u.Parse(url);
	Lf(_L8("server %S (%d)\n"), &url, r);
	if(r!=KErrNone){ui.Say(_L("No valid server in E:\\e6ota.url"), _L("http://host/path/"), KAskSecs); goto done;}
	Show16(sub, u.iHost);
	ui.Draw(_L("Checking for a new Linux"), sub, -1, KNullDesC);
	r=net.Open(u);
	if(r!=KErrNone){
		msg.Format(_L("No connection (%d)"), r);
		ui.Say(msg, sub, KAskSecs);
		goto done;
	}
	{
		TPtr8 t=text->Des();
		TBufSink sink(t);
		r=net.Get(_L8("manifest.2"), 0, -1, sink);
		if(r==KErrNotFound){
			t.Zero();
			r=net.Get(_L8("manifest"), 0, -1, sink);
		}
		if(r!=KErrNone){
			msg.Format(_L("The server didn't answer (%d)"), r);
			ui.Say(msg, sub, KAskSecs);
			goto done;
		}
		r=e6ota_manifest_open((const char*)t.Ptr(), t.Length(), e6ota_pubkey, &m);
		Lf(_L8("manifest: %s, serial %Lu\n"), e6ota_error(r), m.serial);
		if(r!=E6OTA_OK){
			TBuf<64> why;
			Show16(why, TPtrC8((const TUint8*)e6ota_error(r)));
			ui.Say(_L("The update doesn't verify, not using it"), why, KAskSecs);
			goto done;
		}
	}
	{
		TUint64 cfw=ReadSerial(KCfwVersion);
		Lf(_L8("cfw: ours %Lu, newest %Lu\n"), cfw, m.cfw);
		if(m.cfw>cfw){
			TBuf<160> url;
			Show16(url, TPtrC8((const TUint8*)m.cfw_url));
			msg.Format(_L("New CFW: e6cfw-%Lu, flash it from a computer"), m.cfw);
			ui.Draw(msg, url, -1, _L("Continue"));
			ui.WaitKey(KAskSecs);
		}
		TUint64 installed=ReadSerial(KInstalled);
		TBuf<64> ver;
		Show16(ver, TPtrC8((const TUint8*)m.version));
		if(m.serial<=installed){ui.Say(_L("Linux is up to date"), ver, KAskSecs); goto done;}
		TInt64 total=0;
		for(TInt i=0; i<m.nfiles; i++){total+=(TInt64)m.file[i].size;}
		sub.Format(_L("%S, %d MB"), &ver, (TInt)(total>>20));
		ui.Draw(_L("A new Linux is available"), sub, -1, _L("Download|Exit"));
		if(ui.WaitKey(KAskSecs)!=1){L(_L8("not now\n")); goto done;}
		gFs.MkDirAll(KNewDir);
		TInt64 done=0;
		for(TInt i=0; i<m.nfiles && r==KErrNone; i++){
			const struct e6ota_file& f=m.file[i];
			TBuf<64> path, name;
			name.Copy(TPtrC8((const TUint8*)f.name));
			path.Format(_L("%S%S"), &KNewDir(), &name);
			RFile out;
			TInt have=0;
			if(out.Open(gFs, path, EFileWrite)==KErrNone){
				out.Size(have);
				if((TUint64)have>f.size){out.SetSize(0); have=0;}
			}
			else{r=out.Replace(gFs, path, EFileWrite);}
			if(r!=KErrNone){break;}
			TInt pos=0;
			out.Seek(ESeekEnd, pos);
			if((TUint64)have<f.size){
				msg.Format(_L("Downloading %S"), &name);
				TInt stuck=0;
				for(;;){
					TFileSink sink(out, ui, done+have, total, msg);
					r=net.Get(TPtrC8((const TUint8*)f.path), have, (TInt64)f.size-have, sink);
					if(r!=KErrTimedOut && r!=KErrEof){break;}
					TInt now=0;
					out.Size(now);
					stuck=(now>have) ? 0 : stuck+1;
					have=now;
					if(stuck>=KStuckTries){break;}
					Lf(_L8("http: resuming at %d\n"), have);
					r=net.Reopen();
					if(r!=KErrNone){break;}
				}
				if(r==KErrNotSupported){
					out.SetSize(0);
					pos=0;
					out.Seek(ESeekStart, pos);
					TFileSink again(out, ui, done, total, msg);
					r=net.Get(TPtrC8((const TUint8*)f.path), 0, (TInt64)f.size, again);
				}
				if(r==KErrOverflow){out.SetSize(0);}
			}
			out.Close();
			done+=(TInt64)f.size;
		}
		net.Close();
		if(r==KErrCancel){ui.Say(_L("Stopped"), _L("the download resumes next time"), KAskSecs); goto done;}
		if(r!=KErrNone){
			msg.Format(_L("Download failed (%d)"), r);
			ui.Say(msg, _L("it resumes next time"), KAskSecs);
			goto done;
		}
		done=0;
		for(TInt i=0; i<m.nfiles && r==KErrNone; i++){
			TBuf<64> path, name;
			name.Copy(TPtrC8((const TUint8*)m.file[i].name));
			path.Format(_L("%S%S"), &KNewDir(), &name);
			unsigned char sha[64];
			TInt64 size=0;
			msg.Format(_L("Checking %S"), &name);
			r=HashFile(path, chunk, sha, size, ui, msg, done, total);
			if(r==KErrNone && e6ota_file_check(&m.file[i], size, sha)!=E6OTA_OK){
				Lf(_L8("%s: hash mismatch, deleted\n"), m.file[i].name);
				gFs.Delete(path);
				r=KErrCorrupt;
			}
			done+=(TInt64)m.file[i].size;
		}
		if(r!=KErrNone){ui.Say(_L("The download is damaged"), _L("deleted it, try again"), KAskSecs); goto done;}
		ui.Draw(_L("Installing"), ver, -1, KNullDesC);
		r=Install(m, *text);
		if(r!=KErrNone){
			msg.Format(_L("Installing failed (%d)"), r);
			ui.Say(msg, KNullDesC, KAskSecs);
			goto done;
		}
		ui.Say(_L("Linux updated"), ver, KAskSecs);
	}
done:
	net.Close();
	User::Free(text);
	User::Free(chunk);
	User::Free(url8);
	ui.Close();
}

// aManifest: the full path, manifest.2 when e6-update staged that
static TBool FindStaged(TDes& aDir, TDes& aManifest){
	TDriveList drives;
	if(gFs.DriveList(drives)!=KErrNone){return EFalse;}
	for(TInt d=EDriveD; d<EDriveZ; d++){
		if(d==EDriveE || !drives[d]){continue;}
		aDir.Copy(KStaged);
		aDir[0]=(TText)('A'+d);
		aManifest.Copy(aDir);
		aManifest.Append(_L("manifest.2"));
		if(Exists(aManifest)){return ETrue;}
		aManifest.SetLength(aDir.Length());
		aManifest.Append(_L("manifest"));
		if(Exists(aManifest)){return ETrue;}
	}
	return EFalse;
}

static TInt Copy(const TDesC& aFrom, const TDesC& aTo, TUint8* aBuf, CUi& aUi,
		const TDesC& aMsg, TInt64 aDone, TInt64 aTotal){
	RFile in, out;
	TInt r=in.Open(gFs, aFrom, EFileRead|EFileShareReadersOnly);
	if(r!=KErrNone){return r;}
	r=out.Replace(gFs, aTo, EFileWrite);
	if(r!=KErrNone){in.Close(); return r;}
	TInt64 n=0;
	TInt last=-1;
	for(;;){
		TPtr8 p(aBuf, KChunk);
		r=in.Read(p);
		if(r!=KErrNone || p.Length()==0){break;}
		r=out.Write(p);
		if(r!=KErrNone){break;}
		n+=p.Length();
		TInt pc=aTotal ? (TInt)((aDone+n)*100/aTotal) : 0;
		if(pc!=last){aUi.Draw(aMsg, KNullDesC, pc, KNullDesC); last=pc;}
	}
	out.Close();
	in.Close();
	return r;
}

static void ApplyMain(){
	TBuf<16> dir;
	TBuf<32> mpath, bad;
	if(!FindStaged(dir, mpath)){L(_L8("apply: nothing staged\n")); return;}
	bad.Copy(dir);
	bad.Append(_L("manifest.bad"));
	TBuf8<16> d8;
	d8.Copy(dir);
	Lf(_L8("apply: staged in %S\n"), &d8);
	HBufC8* text=HBufC8::New(E6OTA_MAX_MANIFEST);
	TUint8* chunk=(TUint8*)User::Alloc(KChunk);
	if(!text || !chunk){User::Free(text); User::Free(chunk); return;}
	TPtr8 t=text->Des();
	struct e6ota_manifest m;
	TInt r=ReadSmall(mpath, t);
	if(r==KErrNone){r=e6ota_manifest_open((const char*)t.Ptr(), t.Length(), e6ota_pubkey, &m);}
	Lf(_L8("apply: manifest %d, serial %Lu\n"), r, r==KErrNone ? m.serial : 0);
	if(r!=KErrNone){
		gFs.Delete(bad);
		gFs.Rename(mpath, bad);
		User::Free(text);
		User::Free(chunk);
		return;
	}
	TUint64 installed=ReadSerial(KInstalled);
	if(m.serial<=installed){
		Lf(_L8("apply: %Lu isn't newer than %Lu, dropping it\n"), m.serial, installed);
		gFs.Delete(mpath);
		User::Free(text);
		User::Free(chunk);
		return;
	}
	CUi ui;
	ui.Open(ETrue);
	TBuf<64> ver;
	Show16(ver, TPtrC8((const TUint8*)m.version));
	TInt64 total=0;
	for(TInt i=0; i<m.nfiles; i++){total+=(TInt64)m.file[i].size;}
	gFs.MkDirAll(KNewDir);
	TBuf<96> msg;
	TInt64 done=0;
	for(TInt i=0; i<m.nfiles && r==KErrNone; i++){
		TBuf<64> name, from, to;
		name.Copy(TPtrC8((const TUint8*)m.file[i].name));
		from.Format(_L("%S%S"), &dir, &name);
		to.Format(_L("%S%S"), &KNewDir(), &name);
		msg.Format(_L("Installing %S %S"), &ver, &name);
		r=Copy(from, to, chunk, ui, msg, done, 2*total);
		unsigned char sha[64];
		TInt64 size=0;
		if(r==KErrNone){r=HashFile(to, chunk, sha, size, ui, msg, done+(TInt64)m.file[i].size, 2*total);}
		if(r==KErrNone && e6ota_file_check(&m.file[i], size, sha)!=E6OTA_OK){r=KErrCorrupt;}
		Lf(_L8("apply: %s %d\n"), m.file[i].name, r);
		done+=2*(TInt64)m.file[i].size;
	}
	if(r==KErrNone){r=Install(m, *text);}
	User::Free(text);
	if(r==KErrNone){
		for(TInt i=0; i<m.nfiles; i++){
			TBuf<64> name, from;
			name.Copy(TPtrC8((const TUint8*)m.file[i].name));
			from.Format(_L("%S%S"), &dir, &name);
			gFs.Delete(from);
		}
		gFs.Delete(mpath);
		gFs.FinaliseDrive(dir[0]-'A', RFs::EFinal_RW);
		ui.Draw(_L("Linux updated"), ver, 100, KNullDesC);
		User::After(2000000);
	}
	else{
		for(TInt i=0; i<m.nfiles; i++){
			TBuf<64> name, to;
			name.Copy(TPtrC8((const TUint8*)m.file[i].name));
			to.Format(_L("%S%S"), &KNewDir(), &name);
			gFs.Delete(to);
		}
		gFs.Delete(bad);
		gFs.Rename(mpath, bad);
		msg.Format(_L("The staged update failed (%d)"), r);
		ui.Draw(msg, _L("set aside, Symbian starts"), -1, KNullDesC);
		User::After(4000000);
	}
	Lf(_L8("apply: done %d\n"), r);
	User::Free(chunk);
	ui.Close();
}

GLDEF_C TInt E32Main(){
	gStart.UniversalTime();
	CTrapCleanup* tc=CTrapCleanup::New();
	TBuf<16> cmd;
	if(User::CommandLineLength()<=cmd.MaxLength()){User::CommandLine(cmd);}
	cmd.Trim();
	if(gFs.Connect()==KErrNone){
		TBool apply=(cmd==_L("apply"));
		gLogOk=OpenLog(apply ? _L8("apply") : _L8("update"));
		if(apply){ApplyMain();}
		else{UpdateMain();}
		L(_L8("exit\n"));
		if(gLogOk){gLog.Close();}
		gFs.Close();
	}
	delete tc;
	return KErrNone;
}
