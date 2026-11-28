// netprobe: logs what etel says about the network
#include <e32std.h>
#include <f32file.h>
#include <etelmm.h>
#include <etelpckt.h>

_LIT(KLog, "C:\\netprobe.log");

static RFs gFs;
static RFile gLog;
static TTime gStart;

static void L(const TDesC8& aText){
	TTime now;
	now.UniversalTime();
	TBuf8<24> stamp;
	stamp.Format(_L8("%6d s "), (TInt)(now.MicroSecondsFrom(gStart).Int64()/1000000));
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

GLDEF_C TInt E32Main(){
	gStart.UniversalTime();
	// etel's Open() runs ConstructL(), no cleanup stack = E32USER-CBase 69
	CTrapCleanup* tc=CTrapCleanup::New();
	if(gFs.Connect()!=KErrNone){return KErrGeneral;}
	if(gLog.Replace(gFs, KLog, EFileWrite|EFileShareAny)!=KErrNone){gFs.Close(); return KErrGeneral;}
	L(_L8("netprobe 1\n"));

	RTelServer tel;
	TInt r=tel.Connect();
	Lf(_L8("tel connect %d\n"), r);
	TInt phones=0;
	if(r==KErrNone){r=tel.EnumeratePhones(phones);}
	RTelServer::TPhoneInfo info;
	if(r==KErrNone && phones>0){r=tel.GetPhoneInfo(0, info);}
	TBuf8<64> name8;
	name8.Copy(info.iName);
	Lf(_L8("phones %d, first '%S' (%d)\n"), phones, &name8, r);
	RMobilePhone phone;
	if(r==KErrNone){r=phone.Open(tel, info.iName);}
	Lf(_L8("phone open %d\n"), r);
	RPacketService packet;
	TInt rp=(r==KErrNone) ? packet.Open(phone) : r;
	Lf(_L8("packet open %d\n"), rp);

	TBuf8<200> last;
	for(TInt i=0; r==KErrNone && i<150; i++){
		TRequestStatus s;
		RMobilePhone::TMobilePhoneRegistrationStatus reg=RMobilePhone::ERegistrationUnknown;
		phone.GetNetworkRegistrationStatus(s, reg);
		User::WaitForRequest(s);
		TInt rreg=s.Int();

		RMobilePhone::TMobilePhoneNetworkMode mode=RMobilePhone::ENetworkModeUnknown;
		TInt rmode=phone.GetCurrentMode(mode);

		RMobilePhone::TMobilePhoneNetworkInfoV8 n8;
		RMobilePhone::TMobilePhoneNetworkInfoV8Pckg p8(n8);
		RMobilePhone::TMobilePhoneLocationAreaV1 area;
		phone.GetCurrentNetwork(s, p8, area);
		User::WaitForRequest(s);
		TInt rnet=s.Int(), ver=8, hsdpa=-1, hsupa=-1, access=-1, nmode=-1;
		if(rnet==KErrNone){hsdpa=n8.iHsdpaAvailableIndicator; hsupa=n8.iHsupaAvailableIndicator; access=n8.iAccess; nmode=n8.iMode;}
		else{
			RMobilePhone::TMobilePhoneNetworkInfoV5 n5;
			RMobilePhone::TMobilePhoneNetworkInfoV5Pckg p5(n5);
			phone.GetCurrentNetwork(s, p5, area);
			User::WaitForRequest(s);
			rnet=s.Int(); ver=5;
			if(rnet==KErrNone){hsdpa=n5.iHsdpaAvailableIndicator; access=n5.iAccess; nmode=n5.iMode;}
		}

		RPacketService::TStatus ps=RPacketService::EStatusUnattached;
		TInt rps=(rp==KErrNone) ? packet.GetStatus(ps) : rp;
		TInt nctx=0, maxctx=0;
		if(rp==KErrNone){packet.EnumerateContexts(s, nctx, maxctx); User::WaitForRequest(s);}
		RPacketService::TDynamicCapsFlags caps=0;
		if(rp==KErrNone){packet.GetDynamicCaps(caps);}

		TBuf8<200> line;
		line.Format(_L8("reg %d(%d) mode %d(%d) net v%d %d: mode %d access %d hsdpa %d hsupa %d packet %d(%d) ctx %d dyncaps %x\n"),
			reg, rreg, mode, rmode, ver, rnet, nmode, access, hsdpa, hsupa, ps, rps, nctx, caps);
		if(line!=last){L(line); last=line;}
		User::After(2000000);
	}
	L(_L8("done\n"));
	packet.Close();
	phone.Close();
	tel.Close();
	gLog.Close();
	gFs.Close();
	delete tc;
	return KErrNone;
}
