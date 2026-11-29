// e6bfixup: puts the e6bfix pair of a signed manifest.2 into C:\sys\bin, which e6boot
// tries before Z:. TCB+AllFiles for \sys, so only euser+efsrv and no network
//  e6bfixup install <dir>   <dir>manifest.2, <dir>e6bfix.exe, <dir>e6bfix.ldd
//  e6bfixup revert          the ROM pair again
#include <e32std.h>
#include <f32file.h>
#include "e6ota.h"

_LIT(KLog, "C:\\e6ota.log");
_LIT(KExeC, "C:\\sys\\bin\\e6bfix_0xe1000024.exe");
_LIT(KLddC, "C:\\sys\\bin\\e6bfix.ldd");
_LIT(KExeZ, "Z:\\sys\\bin\\e6bfix_0xe1000024.exe");
_LIT(KLddZ, "Z:\\sys\\bin\\e6bfix.ldd");
_LIT(KSerial, "C:\\private\\e1000096\\serial");
const TInt KChunk=0x10000;

static RFs gFs;
static RFile gLog;
static TBool gLogOk=EFalse;

static void Lf(TRefByValue<const TDesC8> aFmt, ...){
	if(!gLogOk){return;}
	VA_LIST list;
	VA_START(list, aFmt);
	TBuf8<200> line(_L8("bfixup: "));
	line.AppendFormatList(aFmt, list);
	VA_END(list);
	TInt pos=0;
	gLog.Seek(ESeekEnd, pos);
	gLog.Write(line);
	gLog.Flush();
}

static TInt Hash(const TDesC& aName, TUint8* aBuf, unsigned char aSha[64], TInt64& aSize){
	RFile f;
	TInt r=f.Open(gFs, aName, EFileRead|EFileShareReadersOnly);
	if(r!=KErrNone){return r;}
	struct e6ota_sha512 c;
	e6ota_sha512_init(&c);
	aSize=0;
	for(;;){
		TPtr8 p(aBuf, KChunk);
		r=f.Read(p);
		if(r!=KErrNone || p.Length()==0){break;}
		e6ota_sha512_update(&c, p.Ptr(), p.Length());
		aSize+=p.Length();
	}
	f.Close();
	e6ota_sha512_final(&c, aSha);
	return r;
}

static TBool Matches(const TDesC& aName, const struct e6ota_file* aF, TUint8* aBuf){
	unsigned char sha[64];
	TInt64 size=0;
	return aF && Hash(aName, aBuf, sha, size)==KErrNone && e6ota_file_check(aF, size, sha)==E6OTA_OK;
}

static TInt Copy(const TDesC& aFrom, const TDesC& aTo, TUint8* aBuf){
	RFile in, out;
	TInt r=in.Open(gFs, aFrom, EFileRead|EFileShareReadersOnly);
	if(r!=KErrNone){return r;}
	r=out.Replace(gFs, aTo, EFileWrite);
	if(r!=KErrNone){in.Close(); return r;}
	for(;;){
		TPtr8 p(aBuf, KChunk);
		r=in.Read(p);
		if(r!=KErrNone || p.Length()==0){break;}
		r=out.Write(p);
		if(r!=KErrNone){break;}
	}
	if(r==KErrNone){r=out.Flush();}
	out.Close();
	in.Close();
	return r;
}

static TUint64 ReadSerial(){
	RFile f;
	TUint64 v=0;
	if(f.Open(gFs, KSerial, EFileRead)==KErrNone){
		TBuf8<24> b;
		TInt64 n=0;
		if(f.Read(b)==KErrNone){TLex8 lex(b); if(lex.Val(n)==KErrNone && n>0){v=(TUint64)n;}}
		f.Close();
	}
	return v;
}

static void WriteSerial(TUint64 aSerial){
	gFs.MkDirAll(KSerial);
	RFile f;
	if(f.Replace(gFs, KSerial, EFileWrite)!=KErrNone){return;}
	TBuf8<24> b;
	b.Num(aSerial);
	b.Append('\n');
	f.Write(b);
	f.Close();
}

static TInt Revert(){
	TInt a=gFs.Delete(KExeC), b=gFs.Delete(KLddC);
	gFs.FinaliseDrive(EDriveC, RFs::EFinal_RW);
	Lf(_L8("revert: exe %d ldd %d\n"), a, b);
	return (a==KErrNone || a==KErrNotFound) && (b==KErrNone || b==KErrNotFound) ? KErrNone : KErrGeneral;
}

static TInt Install(const TDesC& aDir, TUint8* aBuf){
	TBuf<96> path(aDir);
	path.Append(_L("manifest.2"));
	HBufC8* text=HBufC8::New(E6OTA_MAX_MANIFEST);
	if(!text){return KErrNoMemory;}
	TPtr8 t=text->Des();
	RFile f;
	TInt r=f.Open(gFs, path, EFileRead|EFileShareReadersOnly);
	if(r==KErrNone){r=f.Read(t); f.Close();}
	struct e6ota_manifest m;
	if(r==KErrNone){r=e6ota_manifest_open((const char*)t.Ptr(), t.Length(), e6ota_pubkey, &m)==E6OTA_OK ? KErrNone : KErrCorrupt;}
	User::Free(text);
	Lf(_L8("manifest %d, serial %Lu\n"), r, r==KErrNone ? m.serial : 0);
	if(r!=KErrNone){return r;}
	const struct e6ota_file *exe=NULL, *ldd=NULL;
	for(TInt i=0; i<m.nfiles; i++){
		if(!e6ota_file_boot(&m.file[i])){continue;}
		if(TPtrC8((const TUint8*)m.file[i].name)==_L8("e6bfix.exe")){exe=&m.file[i];}
		else{ldd=&m.file[i];}
	}
	if(m.format!=2 || !exe || !ldd){Lf(_L8("no e6bfix in it\n")); return KErrNotFound;}

	if(Matches(KExeC, exe, aBuf) && Matches(KLddC, ldd, aBuf)){Lf(_L8("already installed\n")); WriteSerial(m.serial); return KErrNone;}
	if(Matches(KExeZ, exe, aBuf) && Matches(KLddZ, ldd, aBuf)){Lf(_L8("the ROM's own pair\n")); WriteSerial(m.serial); return Revert();}
	TUint64 had=ReadSerial();
	if(m.serial<had){Lf(_L8("%Lu is older than %Lu\n"), m.serial, had); return KErrAccessDenied;}

	// copies in \sys\bin only tcb can touch, checked there: nothing can swap them after
	TBuf<64> exeNew(KExeC), lddNew(KLddC);
	exeNew.Append(_L(".new"));
	lddNew.Append(_L(".new"));
	TBuf<96> from(aDir);
	from.Append(_L("e6bfix.exe"));
	r=Copy(from, exeNew, aBuf);
	from.Copy(aDir);
	from.Append(_L("e6bfix.ldd"));
	if(r==KErrNone){r=Copy(from, lddNew, aBuf);}
	if(r==KErrNone && !(Matches(exeNew, exe, aBuf) && Matches(lddNew, ldd, aBuf))){r=KErrCorrupt;}
	Lf(_L8("copied %d\n"), r);
	if(r!=KErrNone){gFs.Delete(exeNew); gFs.Delete(lddNew); return r;}
	gFs.Delete(KExeC);
	gFs.Delete(KLddC);
	r=gFs.Rename(exeNew, KExeC);
	if(r==KErrNone){r=gFs.Rename(lddNew, KLddC);}
	if(r!=KErrNone){
		// half a pair is worse than the ROM's
		gFs.Delete(exeNew);
		gFs.Delete(lddNew);
		Revert();
		Lf(_L8("rename %d, back to the ROM pair\n"), r);
		return r;
	}
	WriteSerial(m.serial);
	gFs.FinaliseDrive(EDriveC, RFs::EFinal_RW);
	Lf(_L8("installed %Lu\n"), m.serial);
	return KErrNone;
}

GLDEF_C TInt E32Main(){
	TBuf<96> cmd;
	if(User::CommandLineLength()>cmd.MaxLength()){return KErrArgument;}
	User::CommandLine(cmd);
	cmd.Trim();
	if(gFs.Connect()!=KErrNone){return KErrGeneral;}
	gLogOk=gLog.Open(gFs, KLog, EFileWrite|EFileShareAny)==KErrNone;
	TInt r=KErrArgument;
	TUint8* buf=(TUint8*)User::Alloc(KChunk);
	_LIT(KInstall, "install ");
	if(!buf){r=KErrNoMemory;}
	else if(cmd==_L("revert")){r=Revert();}
	else if(cmd.Left(KInstall().Length())==KInstall){
		TPtrC dir(cmd.Mid(KInstall().Length()));
		if(dir.Length()>2 && dir.Length()<64 && dir[1]==':' && dir[dir.Length()-1]=='\\' && dir.Find(_L(".."))<0){r=Install(dir, buf);}
	}
	Lf(_L8("done %d\n"), r);
	User::Free(buf);
	if(gLogOk){gLog.Close();}
	gFs.Close();
	return r;
}
