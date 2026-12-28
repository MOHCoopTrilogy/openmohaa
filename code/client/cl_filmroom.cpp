/*
===========================================================================
HZM coop - the Film Room, client side.

  INSTANT REPLAY  `savereplay [name]` (HOME) saves the last cl_replay seconds as a demo. Hosting, the
                  server keeps a whole-map ring (sv_demo.c, sv_savereplay); on someone else's server
                  the client keeps a ring of the messages it received. Every FR_KEY_MS it adds a
                  keyframe: a gamestate built from the current state (as CL_Record_f does) and the
                  newest snapshot re-encoded without delta, in place of that message. The ring drops
                  everything before the newest keyframe that is older than the window; a save writes
                  from that keyframe and leaves out the later keyframe gamestates.
  INFO + PICTURE  every demo this client makes gets demos/<name>.dmi (an info string: kind, maps,
                  date, length, players, point of view) and demos/<name>.jpg (renderer `demothumb`).
                  The browser (cl_uifilmroom.cpp) lists them.
  ANY PLAYER      whole-map demos carry the other players' playerStates after svc_EOF
                  (sv_demo.c SVR_WriteExtension). CL_FR_ParseExtension keeps them per snapshot;
                  `demo_pov <slot|off>` hands the cgame that player's playerState instead, so it
                  draws that player's own first-person view, gun and HUD.
  CLIPS           `demo_markin`, `demo_markout`, `demo_export [name]` (keys [ ] and \ in a demo): a
                  keyframe built at the in point, then the demo's own messages up to the out point.
===========================================================================
*/

#include "client.h"
#include "cl_ui.h"
#include "cl_demomenu.h" // HZM coop [v1.10.62] the split screen's F1 row
#include "../qcommon/bg_compat.h"
#include "../qcommon/demo_animtab.h" // HZM coop [bug-10330]
#include <time.h>

#define FR_KEY_MS		30000
#define FR_EXT_MAGIC	0x48
#define FR_EXT_VERSION	1
#define FR_MAX_XPS		16

qboolean CL_RecordIsHost( void );
void     CL_BeginDownload( const char *localName, const char *remoteName ); // cl_main.cpp

static cvar_t *cl_replay;
static char    frDemoPath[MAX_OSPATH];	// the demo playing (CL_PlayDemo_f's path)
static frProbe_t s_demoProbe;	// [bug-14707] ... and what CL_FR_ProbeDemo said of it

/*
=================================================================
helpers
=================================================================
*/
static const char *FR_CS( int index )
{
	int ofs = cl.gameState.stringOffsets[index];
	return ofs ? cl.gameState.stringData + ofs : "";
}

static const char *FR_MapName( void )
{
	static char map[MAX_QPATH];
	const char  *m = Info_ValueForKey( FR_CS( CS_SERVERINFO ), "mapname" );
	char        *p;

	Q_strncpyz( map, m, sizeof( map ) );
	for ( p = map; *p; p++ ) {
		if ( *p == '/' || *p == '\\' || *p == ':' || *p == '$' || *p == ' ' ) {
			*p = '_';
		}
	}
	return map;
}

static void FR_AutoName( const char *prefix, char *out, int size )
{
	qtime_t t;

	Com_RealTime( &t );
	Com_sprintf( out, size, "%s%04d-%02d-%02d_%02d-%02d-%02d_%s", prefix, t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
		t.tm_hour, t.tm_min, t.tm_sec, FR_MapName() );
}

static void FR_CleanName( const char *in, char *out, int size )
{
	char *p;

	Q_strncpyz( out, in, size );
	Q_CleanStr( out );
	for ( p = out; *p; p++ ) {
		if ( *p == '\\' || *p == ';' || *p == '"' || *p == ',' ) {
			*p = '_';
		}
	}
}

// every player named in the configstrings, comma separated
static void FR_Players( char *out, int size )
{
	int i;

	out[0] = 0;
	for ( i = 0; i < MAX_CLIENTS; i++ ) {
		const char *cs = FR_CS( CS_PLAYERS + i );
		char        name[MAX_NAME_LENGTH];

		if ( !cs[0] ) {
			continue;
		}
		FR_CleanName( Info_ValueForKey( cs, "name" ), name, sizeof( name ) );
		if ( !name[0] ) {
			continue;
		}
		if ( out[0] ) {
			Q_strcat( out, size, "," );
		}
		Q_strcat( out, size, name );
	}
}

void CL_FR_WriteInfo( const char *demoPath, const char *kind, const char *maps, int startReal, int playMs,
	const char *players, const char *pov )
{
	char       info[1024];
	char       path[MAX_OSPATH];
	char      *dot;
	time_t     tt = (time_t)startReal;
	struct tm *lt = localtime( &tt );

	info[0] = 0;
	Info_SetValueForKey( info, "kind", kind );
	Info_SetValueForKey( info, "maps", maps );
	Info_SetValueForKey( info, "time", va( "%d", startReal ) );
	if ( lt ) {
		Info_SetValueForKey( info, "date", va( "%04d-%02d-%02d %02d:%02d", lt->tm_year + 1900, lt->tm_mon + 1,
			lt->tm_mday, lt->tm_hour, lt->tm_min ) );
	}
	Info_SetValueForKey( info, "length", va( "%d", playMs / 1000 ) );
	Info_SetValueForKey( info, "players", players );
	Info_SetValueForKey( info, "pov", pov );
	Info_SetValueForKey( info, "host", Info_ValueForKey( FR_CS( CS_SERVERINFO ), "sv_hostname" ) );

	Q_strncpyz( path, demoPath, sizeof( path ) );
	dot = strrchr( path, '.' );
	if ( dot ) {
		*dot = 0;
	}
	Q_strcat( path, sizeof( path ), ".dmi" );
	FS_WriteFile( path, info, (int)strlen( info ) );
}

// demos/<name>.jpg - the Film Room's picture, from the next rendered frame
static void FR_Thumb( const char *name )
{
	if ( clc.state == CA_ACTIVE && !com_dedicated->integer ) {
		Cbuf_ExecuteText( EXEC_APPEND, va( "demothumb \"%s\"\n", name ) );
	}
}

/*
=================================================================
messages the client builds itself: a gamestate and a full snapshot
=================================================================
*/
static void FR_BuildGamestate( msg_t *buf, int clientNum )
{
	int            i;
	entityState_t *ent;
	entityState_t  nullstate;
	char          *s;

	MSG_Bitstream( buf );
	MSG_WriteLong( buf, clc.reliableSequence );
	MSG_WriteByte( buf, svc_gamestate );
	MSG_WriteLong( buf, clc.serverCommandSequence );
	for ( i = 0; i < MAX_CONFIGSTRINGS; i++ ) {
		if ( !cl.gameState.stringOffsets[i] ) {
			continue;
		}
		s = cl.gameState.stringData + cl.gameState.stringOffsets[i];
		MSG_WriteByte( buf, svc_configstring );
		MSG_WriteShort( buf, (int)CPT_DenormalizeConfigstring( i ) );
		MSG_WriteScrambledBigString( buf, s );
	}
	MSG_GetNullEntityState( &nullstate );
	for ( i = 0; i < MAX_GENTITIES; i++ ) {
		ent = &cl.entityBaselines[i];
		if ( !ent->number ) {
			continue;
		}
		MSG_WriteByte( buf, svc_baseline );
		MSG_WriteDeltaEntity( buf, &nullstate, ent, qtrue, cls.serverFrameTime );
	}
	MSG_WriteByte( buf, svc_EOF );
	MSG_WriteLong( buf, clientNum );
	MSG_WriteLong( buf, clc.checksumFeed );
	MSG_WriteServerFrameTime( buf, cls.serverFrameTime );
	MSG_WriteByte( buf, svc_EOF );
}

static void FR_BuildFullSnapshot( msg_t *buf, const clSnapshot_t *sn )
{
	int           i;
	playerState_t ps = sn->ps;

	MSG_Bitstream( buf );
	MSG_WriteLong( buf, clc.reliableSequence );
	MSG_WriteByte( buf, svc_snapshot );
	MSG_WriteLong( buf, sn->serverTime );
	MSG_WriteByte( buf, sn->serverTimeResidual );
	MSG_WriteByte( buf, 0 );	// not a delta
	MSG_WriteByte( buf, sn->snapFlags );
	MSG_WriteByte( buf, MAX_MAP_AREA_BYTES );
	MSG_WriteData( buf, sn->areamask, MAX_MAP_AREA_BYTES );
	MSG_WriteDeltaPlayerstate( buf, NULL, &ps, cls.serverFrameTime );
	for ( i = 0; i < sn->numEntities; i++ ) {
		entityState_t *es = &cl.parseEntities[( sn->parseEntitiesNum + i ) & ( MAX_PARSE_ENTITIES - 1 )];
		MSG_WriteDeltaEntity( buf, &cl.entityBaselines[es->number], es, qtrue, cls.serverFrameTime );
	}
	MSG_WriteEntityNum( buf, MAX_GENTITIES - 1 );
	MSG_WriteSounds( buf, NULL, 0 );
	MSG_WriteByte( buf, svc_EOF );
}

/*
=================================================================
the client replay ring
=================================================================
*/
typedef struct {
	int   seq, len, time;
	int   skipGS;
	char  map[64];
	byte *data;
} frMsg_t;

static struct {
	frMsg_t *m;
	int      start, count, cap, bytes;
	int      lastKey;
	qboolean sawGamestate;
} ring;

static void FR_RingFreeFirst( void )
{
	frMsg_t *m = &ring.m[ring.start];

	ring.bytes -= m->len;
	Z_Free( m->data );
	m->data = NULL;
	ring.start++;
	ring.count--;
}

static void FR_RingClear( void )
{
	while ( ring.count > 0 ) {
		FR_RingFreeFirst();
	}
	ring.start = 0;
}

static void FR_RingPush( const byte *data, int len, int seq, qboolean isGS, qboolean skipGS )
{
	frMsg_t *m;

	if ( ring.start + ring.count >= ring.cap ) {
		if ( ring.start > 0 ) {
			memmove( ring.m, ring.m + ring.start, ring.count * sizeof( frMsg_t ) );
			ring.start = 0;
		}
		if ( ring.count >= ring.cap ) {
			int      cap = ring.cap ? ring.cap * 2 : 4096;
			frMsg_t *n   = (frMsg_t *)Z_Malloc( cap * sizeof( frMsg_t ) );

			if ( ring.m ) {
				Com_Memcpy( n, ring.m, ring.count * sizeof( frMsg_t ) );
				Z_Free( ring.m );
			}
			ring.m   = n;
			ring.cap = cap;
		}
	}
	m         = &ring.m[ring.start + ring.count++];
	m->seq    = seq;
	m->len    = len;
	m->time   = cls.realtime;
	m->skipGS = skipGS;
	m->map[0] = 0;
	if ( isGS ) {
		Q_strncpyz( m->map, FR_MapName(), sizeof( m->map ) );
	}
	m->data = (byte *)Z_Malloc( len );
	Com_Memcpy( m->data, data, len );
	ring.bytes += len;
}

static void FR_RingPrune( void )
{
	int i, keep = -1, window = cl_replay->integer * 1000;

	for ( i = 0; i < ring.count; i++ ) {
		frMsg_t *m = &ring.m[ring.start + i];
		if ( m->time > cls.realtime - window ) {
			break;
		}
		if ( m->map[0] ) {
			keep = i;
		}
	}
	while ( keep-- > 0 ) {
		FR_RingFreeFirst();
	}
}

static qboolean FR_RingWanted( void )
{
	return cl_replay && cl_replay->integer > 0 && !clc.demoplaying && clc.state == CA_ACTIVE && !CL_RecordIsHost();
}

/*
CL_FR_NoteGamestate - from CL_ParseGamestate: the message being parsed starts a level
*/
void CL_FR_NoteGamestate( void )
{
	ring.sawGamestate = qtrue;
}

/*
CL_FR_NoteMessage - from CL_PacketEvent, after the message is parsed (the bytes a client demo would write)
*/
void CL_FR_NoteMessage( msg_t *msg, int headerBytes )
{
	static byte buf[MAX_MSGLEN];
	msg_t       m;
	qboolean    isGS = ring.sawGamestate;

	ring.sawGamestate = qfalse;
	if ( !FR_RingWanted() ) {
		if ( ring.count ) {
			FR_RingClear();
		}
		return;
	}
	if ( isGS ) {
		FR_RingPush( msg->data + headerBytes, msg->cursize - headerBytes, clc.serverMessageSequence, qtrue, qfalse );
		ring.lastKey = cls.realtime;
		FR_RingPrune();
		return;
	}
	if ( !ring.count || cls.realtime - ring.lastKey >= FR_KEY_MS ) {
		if ( cl.snap.valid && cl.snap.messageNum == clc.serverMessageSequence ) {
			// a keyframe in place of this message
			MSG_Init( &m, buf, sizeof( buf ) );
			FR_BuildGamestate( &m, clc.clientNum );
			if ( !m.overflowed ) {
				FR_RingPush( m.data, m.cursize, clc.serverMessageSequence - 1, qtrue, ring.count > 0 );
				MSG_Init( &m, buf, sizeof( buf ) );
				FR_BuildFullSnapshot( &m, &cl.snap );
				if ( !m.overflowed ) {
					FR_RingPush( m.data, m.cursize, clc.serverMessageSequence, qfalse, qfalse );
					ring.lastKey = cls.realtime;
					FR_RingPrune();
					return;
				}
			}
		}
		if ( !ring.count ) {
			return;	// wait for a snapshot to start on
		}
	}
	FR_RingPush( msg->data + headerBytes, msg->cursize - headerBytes, clc.serverMessageSequence, qfalse, qfalse );
	FR_RingPrune();
}

void CL_FR_Disconnected( void )
{
	FR_RingClear();
	ring.sawGamestate = qfalse;
}

static qboolean FR_SaveClientRing( const char *name )
{
	char         path[MAX_OSPATH];
	char         maps[256];
	char         players[512];
	char         pov[MAX_NAME_LENGTH];
	fileHandle_t f;
	int          i, len, first, last, playMs = 0, prev = 0;
	qtime_t      t;

	if ( ring.count <= 0 ) {
		Com_Printf( "savereplay: nothing kept yet (cl_replay %d)\n", cl_replay->integer );
		return qfalse;
	}
	Com_sprintf( path, sizeof( path ), "demos/%s.dm_%d", name, com_protocol->integer );
	f = FS_FOpenFileWrite( path );
	if ( !f ) {
		Com_Printf( "^1savereplay: couldn't open %s\n", path );
		return qfalse;
	}
	first   = ring.start;
	last    = ring.start + ring.count;
	maps[0] = 0;
	for ( i = first; i < last; i++ ) {
		frMsg_t *m = &ring.m[i];

		if ( m->skipGS && i != first ) {
			continue;
		}
		if ( m->map[0] ) {
			const char *lastMap = strrchr( maps, ' ' ) ? strrchr( maps, ' ' ) + 1 : maps;
			if ( Q_stricmp( lastMap, m->map ) ) {
				if ( maps[0] ) {
					Q_strcat( maps, sizeof( maps ), " " );
				}
				Q_strcat( maps, sizeof( maps ), m->map );
			}
		} else {
			if ( prev && m->time - prev > 0 && m->time - prev < 1000 ) {
				playMs += m->time - prev;
			}
			prev = m->time;
		}
		len = LittleLong( m->seq );
		FS_Write( &len, 4, f );
		len = LittleLong( m->len );
		FS_Write( &len, 4, f );
		FS_Write( m->data, m->len, f );
	}
	len = -1;
	FS_Write( &len, 4, f );
	FS_Write( &len, 4, f );
	FS_FCloseFile( f );
	DemoAnimTab_Update( path, CL_DemoAnimTab_Map(), FR_CS, CS_MODELS, MAX_MODELS ); // HZM coop [bug-10330]

	FR_Players( players, sizeof( players ) );
	FR_CleanName( Cvar_VariableString( "name" ), pov, sizeof( pov ) );
	CL_FR_WriteInfo( path, "replay", maps, Com_RealTime( &t ) - playMs / 1000, playMs, players, pov );
	Com_Printf( "^~^~^ FRREPLAY client file=%s seconds=%d ring_kb=%d\n", path, playMs / 1000, ring.bytes / 1024 );
	return qtrue;
}

/*
savereplay [name] - HOME
*/
static void FR_SaveReplay_f( void )
{
	char name[MAX_QPATH];

	if ( clc.state != CA_ACTIVE || clc.demoplaying ) {
		Com_Printf( "savereplay: only while playing\n" );
		return;
	}
	if ( Cmd_Argc() > 1 ) {
		Q_strncpyz( name, Cmd_Argv( 1 ), sizeof( name ) );
	} else {
		FR_AutoName( "replay_", name, sizeof( name ) );
	}
	if ( CL_RecordIsHost() ) {
		Cbuf_ExecuteText( EXEC_NOW, va( "sv_savereplay \"%s\"\n", name ) );
	} else if ( !FR_SaveClientRing( name ) ) {
		return;
	} else {
		Com_Printf( "^2[REPLAY] saved the last %d seconds -> demos/%s\n", cl_replay->integer, name );
	}
	FR_Thumb( name );
}

/*
=================================================================
info for the client's own demos (CL_Record_f / CL_StopRecord_f)
=================================================================
*/
static struct {
	qboolean active;
	char     name[MAX_QPATH];
	char     maps[256];
	int      startReal;
	int      playMs, lastServerTime;
} rec;

void CL_FR_RecordStarted( const char *name, qboolean whole )
{
	qtime_t t;

	FR_Thumb( name );
	if ( whole ) {
		return;	// the server writes the info of a whole-map demo
	}
	rec.active = qtrue;
	Q_strncpyz( rec.name, name, sizeof( rec.name ) );
	Q_strncpyz( rec.maps, FR_MapName(), sizeof( rec.maps ) );
	rec.startReal      = Com_RealTime( &t );
	rec.playMs         = 0;
	rec.lastServerTime = 0;
}

static void FR_RecordFrame( void )
{
	const char *m;
	const char *lastMap;

	if ( !rec.active || !cl.snap.valid ) {
		return;
	}
	if ( rec.lastServerTime && cl.snap.serverTime - rec.lastServerTime > 0 && cl.snap.serverTime - rec.lastServerTime < 1000 ) {
		rec.playMs += cl.snap.serverTime - rec.lastServerTime;
	}
	rec.lastServerTime = cl.snap.serverTime;
	m       = FR_MapName();
	lastMap = strrchr( rec.maps, ' ' ) ? strrchr( rec.maps, ' ' ) + 1 : rec.maps;
	if ( m[0] && Q_stricmp( lastMap, m ) ) {
		Q_strcat( rec.maps, sizeof( rec.maps ), " " );
		Q_strcat( rec.maps, sizeof( rec.maps ), m );
	}
}

void CL_FR_RecordStopped( void )
{
	char players[512], pov[MAX_NAME_LENGTH], path[MAX_OSPATH];

	if ( !rec.active ) {
		return;
	}
	rec.active = qfalse;
	FR_Players( players, sizeof( players ) );
	FR_CleanName( Cvar_VariableString( "name" ), pov, sizeof( pov ) );
	Com_sprintf( path, sizeof( path ), "demos/%s.dm_%d", rec.name, com_protocol->integer );
	CL_FR_WriteInfo( path, "client", rec.maps, rec.startReal, rec.playMs, players, pov );
}

/*
=================================================================
other players' playerStates (whole-map demos)
=================================================================
*/
typedef struct {
	int           messageNum;
	int           count;
	int           client[FR_MAX_XPS];
	playerState_t ps[FR_MAX_XPS];
} frSnapX_t;

static struct {
	playerState_t prev[MAX_CLIENTS];
	qboolean      valid[MAX_CLIENTS];
	frSnapX_t     snap[PACKET_BACKUP];
	int           pov;			// demo_pov, -1 = the recorded player
	qboolean      seen;			// this demo carries the block
} xps;

void CL_FR_InvalidateExtension( void )
{
	int i;

	for ( i = 0; i < MAX_CLIENTS; i++ ) {
		xps.valid[i] = qfalse;
	}
	for ( i = 0; i < PACKET_BACKUP; i++ ) {
		xps.snap[i].messageNum = -1;
	}
}

void CL_FR_DemoStarted( const char *path )
{
	Q_strncpyz( frDemoPath, path, sizeof( frDemoPath ) );
	s_demoProbe = CL_FR_ProbeDemo( path, qtrue );
	CL_FR_InvalidateExtension();
	{
		// HZM coop [bug-10540] the F1 menu's "Recording names" line shows the file playing
		char        b[MAX_QPATH];
		char       *dot;
		const char *s = strrchr( path, '/' );

		Q_strncpyz( b, s ? s + 1 : path, sizeof( b ) );
		dot = strrchr( b, '.' );
		if ( dot ) {
			*dot = 0;
		}
		Cvar_Set( "demo_fileName", b );
	}
	xps.pov  = -1;
	xps.seen = qfalse;
}

/*
CL_FR_ProbeDemo - [bug-14707] can this build read the recording? Decided by reading it, because the older builds put
nothing in the file that names its layout. The first message (the gamestate) says it all for most: a stamp, or none and
entity records that do not decode, which is a build before v1.5.0 (4 Sep 2026: 11-bit entity numbers, 12 are read). Of the
rest, v1.5.0 and v1.5.1 differ only inside the sound records, so the first messages with sounds are read both ways and the
way that lands on a valid next command wins (sounds = qfalse: the list only asks whether it plays).
*/
static qboolean FR_ProbeReadMsg( fileHandle_t f, msg_t *m, byte *data )
{
	int head[2];

	if ( FS_Read( head, 8, f ) != 8 ) {
		return qfalse;
	}
	head[1] = LittleLong( head[1] );
	if ( head[1] <= 0 || head[1] > MAX_MSGLEN || FS_Read( data, head[1], f ) != head[1] ) {
		return qfalse;
	}
	MSG_Init( m, data, MAX_MSGLEN );
	m->cursize = head[1];
	MSG_Bitstream( m );
	MSG_ReadLong( m ); // reliable acknowledge
	return qtrue;
}

// after a snapshot's sounds: do the bytes go on as a message does?
static qboolean FR_ProbeTail( msg_t m, int wire )
{
	static server_sound_t snd[64];
	int                   n = 0, cmd;

	MSG_SetHzmWire( wire );
	MSG_ReadSounds( &m, snd, &n );
	for ( ;; ) {
		if ( m.readcount > m.cursize ) {
			return qfalse;
		}
		cmd = MSG_ReadByte( &m );
		switch ( cmd ) {
		case svc_nop:
			continue;
		case svc_centerprint:
			MSG_ReadScrambledString( &m );
			continue;
		case svc_cgameMessage:	// read by the cgame only
		case svc_EOF:
			return qtrue;
		default:
			return qfalse;
		}
	}
}

static frProbe_t FR_Probe( fileHandle_t f, byte *data, qboolean sounds )
{
	entityState_t        null, es;
	static playerState_t ps;
	msg_t                m;
	int                  cmd, i, tries, asNew = 0, asV15 = 0, stamp = -1;

	if ( !FR_ProbeReadMsg( f, &m, data ) || MSG_ReadByte( &m ) != svc_gamestate ) {
		return FRP_UNKNOWN;
	}
	MSG_ReadLong( &m );
	MSG_GetNullEntityState( &null );
	for ( ;; ) {
		if ( m.readcount > m.cursize ) {
			return stamp < 0 ? FRP_UNKNOWN : FRP_OLD;
		}
		cmd = MSG_ReadByte( &m );
		if ( cmd == svc_EOF ) {
			break;
		}
		if ( cmd == svc_configstring ) {
			i             = MSG_ReadShort( &m );
			const char *s = MSG_ReadScrambledBigString( &m );
			if ( i == CS_SERVERINFO && stamp < 0 ) {
				const char *w = Info_ValueForKey( s, "sv_hzmwire" );
				if ( !strstr( s, "mapname" ) ) {
					return FRP_UNKNOWN;
				}
				stamp = *w ? atoi( w ) : 1;
				if ( stamp > 1 ) {
					return stamp > HZM_WIRE ? FRP_NEWER : FRP_PLAYS;
				}
			}
		} else if ( cmd == svc_baseline ) {
			i = MSG_ReadEntityNum( &m );
			MSG_ReadDeltaEntity( &m, &null, &es, i, cls.serverFrameTime );
			if ( i >= MAX_GENTITIES || MSG_ProbeBad() ) {
				return stamp < 0 ? FRP_UNKNOWN : FRP_OLD;
			}
		} else {
			return stamp < 0 ? FRP_UNKNOWN : FRP_OLD;
		}
	}
	if ( stamp < 0 ) {
		return FRP_UNKNOWN;
	}
	for ( tries = 0; sounds && tries < 2000 && abs( asNew - asV15 ) < 3 && FR_ProbeReadMsg( f, &m, data ); tries++ ) {
		while ( ( cmd = MSG_ReadByte( &m ) ) == svc_serverCommand && m.readcount <= m.cursize ) {
			MSG_ReadLong( &m );
			MSG_ReadScrambledString( &m );
		}
		if ( cmd != svc_snapshot ) {
			continue;
		}
		MSG_ReadLong( &m );
		MSG_ReadByte( &m );
		MSG_ReadByte( &m );
		MSG_ReadByte( &m );
		for ( i = MSG_ReadByte( &m ); i > 0 && m.readcount <= m.cursize; i-- ) {
			MSG_ReadByte( &m );
		}
		// how many bits a delta takes does not depend on its base
		MSG_ReadDeltaPlayerstate( &m, NULL, &ps, cls.serverFrameTime );
		while ( m.readcount <= m.cursize && !MSG_ProbeBad() && ( i = MSG_ReadEntityNum( &m ) ) != MAX_GENTITIES - 1 ) {
			MSG_ReadDeltaEntity( &m, &null, &es, i, cls.serverFrameTime );
		}
		if ( m.readcount > m.cursize || MSG_ProbeBad() ) {
			break;
		}
		asNew += FR_ProbeTail( m, 1 ) ? 1 : 0;
		asV15 += FR_ProbeTail( m, 0 ) ? 1 : 0;
	}
	Com_DPrintf( "^~^~^ FRPROBE unstamped: %d messages read, sounds fit %d as v1.5.2+, %d as v1.5.0/1\n", tries, asNew, asV15 );
	return asV15 > asNew ? FRP_V15 : FRP_PLAYS;
}

frProbe_t CL_FR_ProbeDemo( const char *path, qboolean sounds )
{
	fileHandle_t f = 0;
	frProbe_t    r = FRP_UNKNOWN;
	int          wire = MSG_GetHzmWire();
	byte        *data;

	if ( FS_FOpenFileRead( path, &f, qtrue, qtrue ) <= 0 || !f ) {
		return r;
	}
	data = (byte *)calloc( 1, MAX_MSGLEN + 16 );
	if ( data ) {
		MSG_Probe( qtrue );
		r = FR_Probe( f, data, sounds );
		MSG_Probe( qfalse );
		MSG_SetHzmWire( wire );
		free( data );
	}
	FS_FCloseFile( f );
	return r;
}

/*
A recording that cannot play. [bug-14707] An error drop prints to the console and shows the menu again, so the player saw
nothing happen: the reason goes into the text box on the next frame (as CL_ByoJoinFrame does). Any error that ends a
playback does this, not only the ones named here.
*/
static qboolean s_refusedBox;
static qboolean s_oldGamestate;

qboolean CL_FR_DemoV15( void )
{
	return s_demoProbe == FRP_V15 ? qtrue : qfalse;
}

void CL_FR_OldGamestate( qboolean reading )
{
	s_oldGamestate = reading;
}

void CL_FR_DemoRefused( void )
{
	s_refusedBox = qtrue;
}

void CL_FR_DemoErrorDrop( void )
{
	if ( !clc.demoplaying || Cvar_VariableIntegerValue( "com_errorCode" ) != ERR_DROP ) {
		return;
	}
	CL_FR_DemoRefused();
	if ( s_oldGamestate || s_demoProbe == FRP_OLD ) {
		Cvar_Set( "com_errorMessage", "This recording was made before version 1.5 (early September 2026).\n\n"
			"It stores the game in an older form that can no longer be played." );
	}
	s_oldGamestate = qfalse;
}

/*
CL_FR_ParseExtension - from CL_ParseServerMessage after svc_EOF, while a demo plays
*/
void CL_FR_ParseExtension( msg_t *msg )
{
	int           i, n;
	frSnapX_t    *sx;
	playerState_t tmp;

	if ( !clc.demoplaying || msg->readcount >= msg->cursize ) {
		return;
	}
	if ( MSG_ReadByte( msg ) != FR_EXT_MAGIC ) {
		return;
	}
	if ( MSG_ReadByte( msg ) != FR_EXT_VERSION ) {
		return;
	}
	n = MSG_ReadByte( msg );
	if ( n < 0 || n > MAX_CLIENTS ) {
		return;
	}
	xps.seen = qtrue;
	if ( Cvar_VariableIntegerValue( "demo_frDebug" ) ) {
		Com_Printf( "^~^~^ FREXT msg=%d snap=%d valid=%d n=%d\n", clc.serverMessageSequence, cl.snap.messageNum, cl.snap.valid, n );
	}
	sx       = NULL;
	if ( cl.snap.valid && cl.snap.messageNum == clc.serverMessageSequence ) {
		sx             = &xps.snap[cl.snap.messageNum & PACKET_MASK];
		sx->messageNum = cl.snap.messageNum;
		sx->count      = 0;
	}
	for ( i = 0; i < n; i++ ) {
		int      c    = MSG_ReadByte( msg );
		qboolean full = MSG_ReadBits( msg, 1 ) ? qtrue : qfalse;

		if ( c < 0 || c >= MAX_CLIENTS ) {
			return;
		}
		// the bits a delta takes do not depend on its base, so an unknown base still reads cleanly
		MSG_ReadDeltaPlayerstate( msg, full ? NULL : &xps.prev[c], &tmp, cls.serverFrameTime );
		xps.prev[c] = tmp;
		if ( full ) {
			xps.valid[c] = qtrue;
		}
		if ( sx && xps.valid[c] && sx->count < FR_MAX_XPS ) {
			sx->client[sx->count] = c;
			sx->ps[sx->count]     = tmp;
			sx->count++;
		}
	}
}

/*
CL_FR_PovSnapshot - from CL_GetSnapshot: watching another player hands the cgame that player's playerState
*/
void CL_FR_PovSnapshot( int snapshotNumber, playerState_t *ps )
{
	frSnapX_t *sx;
	int        i;

	if ( !clc.demoplaying || xps.pov < 0 || xps.pov == ps->clientNum ) {
		return;
	}
	sx = &xps.snap[snapshotNumber & PACKET_MASK];
	if ( Cvar_VariableIntegerValue( "demo_frDebug" ) ) {
		Com_Printf( "^~^~^ FRPOVDBG snap=%d sx=%d count=%d first=%d\n", snapshotNumber, sx->messageNum, sx->count, sx->count ? sx->client[0] : -1 );
	}
	if ( sx->messageNum != snapshotNumber ) {
		return;
	}
	for ( i = 0; i < sx->count; i++ ) {
		if ( sx->client[i] == xps.pov ) {
			*ps = sx->ps[i];
			return;
		}
	}
}

int CL_FR_PovClient( void )
{
	return clc.demoplaying ? xps.pov : -1;
}

static void FR_Pov_f( void )
{
	const char *a;

	if ( !clc.demoplaying ) {
		Com_Printf( "demo_pov: only while a demo plays\n" );
		return;
	}
	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "demo_pov <slot | next | off> - watch another player through his own eyes (whole-map demos)\n" );
		return;
	}
	a = Cmd_Argv( 1 );
	if ( !Q_stricmp( a, "off" ) || !Q_stricmp( a, "-1" ) ) {
		xps.pov = -1;
	} else if ( !Q_stricmp( a, "next" ) ) {
		frSnapX_t *sx = &xps.snap[cl.snap.messageNum & PACKET_MASK];
		int        i, best = -1;

		if ( sx->messageNum == cl.snap.messageNum ) {
			for ( i = 0; i < sx->count; i++ ) {
				if ( sx->client[i] > xps.pov && ( best < 0 || sx->client[i] < best ) ) {
					best = sx->client[i];
				}
			}
		}
		xps.pov = best;	// past the last one: back to the recorded player
	} else {
		xps.pov = atoi( a );
	}
	if ( xps.pov >= 0 && !xps.seen ) {
		Com_Printf( "demo_pov: this demo has only the recording player's own view (record it as host for all of them)\n" );
		xps.pov = -1;
	}
	Com_Printf( "^~^~^ FRPOV slot=%d\n", xps.pov );
}

/*
=================================================================
picture-in-picture (demo editor #7)

  `demo_pip <slot | next | prev | toggle | off>` puts a second, small view in a screen corner: another
  player's own eyes (whole-map demos; the recorded player's eyes are always there, e.g. under the free
  camera). Each frame, before the cgame draws, this publishes the watched player's eye - origin +
  viewheight and view angles, interpolated between the snapshots around cl.serverTime exactly as the
  cgame interpolates the world - and the corner, in the ROM cvar demo_pip:
      "slot  x y z  pitch yaw roll  fov  rx ry rw rh"   (rect: fractions of the screen, from top left)
  The gl2 renderer draws that view of the same scene into its own buffer and tone-maps it into the
  corner after the main post chain (tr_hzm_demopip.c), so no lens / scope / injury state of the main
  view ever reaches it. The cgame draws the frame and the name (cg_demopip.c).
  demo_pipCorner 0-3 (top left, top right, bottom left, bottom right), demo_pipSize (width, 0.15-0.5).
=================================================================
*/
static struct {
	int     slot;           // -1 = off
	cvar_t *cv, *corner, *size;
	int     missMs;         // real time the watched player was last found
} pip = { -1 };

static const playerState_t *FR_PipPs( int messageNum, const clSnapshot_t *s, int slot )
{
	const frSnapX_t *sx;
	int              i;

	if ( s->ps.clientNum == slot ) {
		return &s->ps;
	}
	sx = &xps.snap[messageNum & PACKET_MASK];
	if ( sx->messageNum != messageNum ) {
		return NULL;
	}
	for ( i = 0; i < sx->count; i++ ) {
		if ( sx->client[i] == slot ) {
			return &sx->ps[i];
		}
	}
	return NULL;
}

// the players whose eyes this snapshot carries, sorted: the recorded player + the extension block
static int FR_PipCandidates( int *out )
{
	const frSnapX_t *sx = &xps.snap[cl.snap.messageNum & PACKET_MASK];
	int              n = 0, i, j, t;

	if ( !cl.snap.valid ) {
		return 0;
	}
	out[n++] = cl.snap.ps.clientNum;
	if ( sx->messageNum == cl.snap.messageNum ) {
		for ( i = 0; i < sx->count && n < MAX_CLIENTS; i++ ) {
			if ( sx->client[i] != cl.snap.ps.clientNum ) {
				out[n++] = sx->client[i];
			}
		}
	}
	for ( i = 1; i < n; i++ ) {
		for ( j = i; j > 0 && out[j - 1] > out[j]; j-- ) {
			t = out[j]; out[j] = out[j - 1]; out[j - 1] = t;
		}
	}
	return n;
}

static void FR_PipOff( void )
{
	pip.slot = -1;
	if ( pip.cv && pip.cv->string[0] ) {
		Cvar_Set( "demo_pip", "" );
	}
}

void CL_FR_PipFrame( void )
{
	const clSnapshot_t  *a = NULL, *b = NULL, *s;
	const playerState_t *pa, *pb;
	int                  ma = -1, mb = -1, k, m, i, corner;
	float                f = 0.0f, fov, rw, rh, rx, ry, aspect;
	vec3_t               eye, eb, ang;

	if ( !pip.cv ) {
		return;
	}
	if ( CL_DemoPhoto_Active( ) || CL_DemoRender_Tiling( ) ) { // HZM coop [v1.10.59] a photo / tiled render: no corner view in its tiles
		if ( pip.cv->string[0] ) {
			Cvar_Set( "demo_pip", "" );
		}
		return;
	}
	if ( !clc.demoplaying ) {
		if ( pip.slot >= 0 || pip.cv->string[0] ) {
			FR_PipOff();
		}
		return;
	}
	if ( pip.slot < 0 || !cl.snap.valid || CL_FR_SplitOn() ) {   // [v1.10.62] no corner over a split screen
		if ( pip.cv->string[0] ) {
			Cvar_Set( "demo_pip", "" );
		}
		return;
	}
	// the snapshot at or before the cgame's time (a) and the one after it (b)
	for ( k = 0; k < PACKET_BACKUP; k++ ) {
		m = cl.snap.messageNum - k;
		s = &cl.snapshots[m & PACKET_MASK];
		if ( !s->valid || s->messageNum != m ) {
			continue;
		}
		if ( s->serverTime > cl.serverTime ) {
			b = s; mb = m;
			continue;
		}
		a = s; ma = m;
		break;
	}
	if ( !a ) {
		a = b; ma = mb; b = NULL;
	}
	pa = a ? FR_PipPs( ma, a, pip.slot ) : NULL;
	pb = b ? FR_PipPs( mb, b, pip.slot ) : NULL;
	if ( !pa ) {
		pa = pb; pb = NULL;
	}
	if ( !pa ) {
		// not in these snapshots (left, or the demo has only the recorded player's view): hide, keep the choice
		if ( pip.cv->string[0] && Sys_Milliseconds() - pip.missMs > 250 ) {
			Cvar_Set( "demo_pip", "" );
		}
		return;
	}
	pip.missMs = Sys_Milliseconds();
	VectorCopy( pa->origin, eye );
	eye[2] += pa->viewheight;
	VectorCopy( pa->viewangles, ang );
	fov = pa->fov;
	if ( pb && b->serverTime > a->serverTime ) {
		f = (float)( cl.serverTime - a->serverTime ) / (float)( b->serverTime - a->serverTime );
		f = f < 0.0f ? 0.0f : ( f > 1.0f ? 1.0f : f );
		VectorCopy( pb->origin, eb );
		eb[2] += pb->viewheight;
		if ( Distance( eye, eb ) < 128.0f ) {   // farther = a respawn / teleport: no sweep across the map
			for ( i = 0; i < 3; i++ ) {
				eye[i] += ( eb[i] - eye[i] ) * f;
				ang[i] = LerpAngle( ang[i], pb->viewangles[i], f );
			}
			fov += ( pb->fov - fov ) * f;
		}
	}
	if ( fov < 10.0f || fov > 160.0f ) {
		fov = 80.0f;
	}

	// the corner: demo_pipSize of the screen width, the screen's own aspect, a small margin
	rw = pip.size->value;
	rw = rw < 0.15f ? 0.15f : ( rw > 0.5f ? 0.5f : rw );
	rh = rw;   // fractions of width and height alike = the screen's aspect
	aspect = cls.glconfig.vidHeight > 0 ? (float)cls.glconfig.vidWidth / (float)cls.glconfig.vidHeight : 16.0f / 9.0f;
	corner = pip.corner->integer & 3;
	rx = ( corner & 1 ) ? 1.0f - rw - 0.015f : 0.015f;
	{
		// bug-10343: inside demo_letterbox's bars (cg_demoedit.c CG_DemoEdLetterbox: under 1.2 = 2.39, bar rounded),
		// else the cgame's bar is painted over the top of the pasted corner picture
		float lb = Cvar_VariableValue( "demo_letterbox" ), bar = 0.0f, top, bot, H = (float)cls.glconfig.vidHeight;

		if ( lb > 0.0f && H > 0.0f ) {
			bar = ( H - (float)cls.glconfig.vidWidth / ( lb < 1.2f ? 2.39f : lb ) ) * 0.5f;
			bar = bar < 1.0f ? 0.0f : (float)(int)( bar + 0.5f ) / H;
		}
		top = bar + 0.015f * aspect;
		bot = 1.0f - bar - 0.015f * aspect;
		if ( rh > bot - top ) {   // a very wide letterbox: shrink the corner to the picture's height
			rh = rw = bot - top;
			rx = ( corner & 1 ) ? 1.0f - rw - 0.015f : 0.015f;
		}
		ry = ( corner & 2 ) ? bot - rh : top;
	}
	Cvar_Set( "demo_pip", va( "%d %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.4f %.4f %.4f %.4f", pip.slot, eye[0], eye[1], eye[2],
	                          ang[0], ang[1], ang[2], fov, rx, ry, rw, rh ) );
}

static void FR_Pip_f( void )
{
	int         c[MAX_CLIENTS], n, i, cur, main, dir;
	const char *a;

	if ( !clc.demoplaying ) {
		Com_Printf( "demo_pip: only while a demo plays\n" );
		return;
	}
	if ( Cmd_Argc() < 2 ) {
		Com_Printf( "demo_pip <slot | next | prev | toggle | off> - another player's eyes in a corner (demo_pipCorner 0-3, demo_pipSize)\n" );
		return;
	}
	a    = Cmd_Argv( 1 );
	n    = FR_PipCandidates( c );
	main = xps.pov >= 0 ? xps.pov : cl.snap.ps.clientNum;   // whose eyes the main view is
	if ( !Q_stricmp( a, "off" ) || !Q_stricmp( a, "-1" ) || ( !Q_stricmp( a, "toggle" ) && pip.slot >= 0 ) ) {
		FR_PipOff();
		Com_Printf( "^~^~^ FRPIP slot=-1\n" );
		return;
	}
	if ( !Q_stricmp( a, "next" ) || !Q_stricmp( a, "prev" ) || !Q_stricmp( a, "toggle" ) ) {
		dir = Q_stricmp( a, "prev" ) ? 1 : -1;
		cur = -1;
		for ( i = 0; i < n; i++ ) {
			if ( c[i] == pip.slot ) {
				cur = i;
			}
		}
		pip.slot = -1;
		// the next player after the current one, wrapping; the main view's own player only when there is nobody else
		for ( i = 1; i <= n; i++ ) {
			int j = cur < 0 ? ( dir > 0 ? i - 1 : n - i ) : ( ( cur + dir * i ) % n + n ) % n;
			if ( c[j] != main ) {
				pip.slot = c[j];
				break;
			}
		}
		if ( pip.slot < 0 && n > 0 ) {
			pip.slot = c[0];
		}
	} else {
		pip.slot = atoi( a );
		if ( pip.slot < 0 || pip.slot >= MAX_CLIENTS ) {
			pip.slot = -1;
		}
	}
	pip.missMs = Sys_Milliseconds();
	if ( pip.slot >= 0 && n <= 1 && pip.slot != cl.snap.ps.clientNum ) {
		Com_Printf( "demo_pip: this demo has only the recording player's own view (record it as host for all of them)\n" );
	}
	Com_Printf( "^~^~^ FRPIP slot=%d\n", pip.slot );
}

/*
=================================================================
clips
=================================================================
*/
static struct {
	qboolean in, out;
	int      inOffset, outOffset;
	int      inMs, outMs;
	byte    *key;		// gamestate + full snapshot at the in point, as file records
	int      keyLen;
	char     file[MAX_OSPATH];
} clip;

static void FR_ClipClear( void )
{
	if ( clip.key ) {
		Z_Free( clip.key );
	}
	Com_Memset( &clip, 0, sizeof( clip ) );
}

static int FR_AppendRecord( byte *out, int seq, const msg_t *m )
{
	int v = LittleLong( seq );
	Com_Memcpy( out, &v, 4 );
	v = LittleLong( m->cursize );
	Com_Memcpy( out + 4, &v, 4 );
	Com_Memcpy( out + 8, m->data, m->cursize );
	return 8 + m->cursize;
}

static void FR_MarkIn_f( void )
{
	static byte gs[MAX_MSGLEN], sn[MAX_MSGLEN];
	msg_t       mg, ms;

	if ( !clc.demoplaying || !clc.demofile || !cl.snap.valid ) {
		Com_Printf( "demo_markin: only while a demo plays\n" );
		return;
	}
	FR_ClipClear();
	MSG_Init( &mg, gs, sizeof( gs ) );
	FR_BuildGamestate( &mg, clc.clientNum );
	MSG_Init( &ms, sn, sizeof( sn ) );
	FR_BuildFullSnapshot( &ms, &cl.snap );
	if ( mg.overflowed || ms.overflowed ) {
		Com_Printf( "^1demo_markin: could not build the clip's first frame\n" );
		return;
	}
	clip.key    = (byte *)Z_Malloc( mg.cursize + ms.cursize + 16 );
	clip.keyLen = FR_AppendRecord( clip.key, cl.snap.messageNum - 1, &mg );
	clip.keyLen += FR_AppendRecord( clip.key + clip.keyLen, cl.snap.messageNum, &ms );
	clip.inOffset = FS_FTell( clc.demofile );
	clip.inMs     = cl.snap.serverTime;
	Q_strncpyz( clip.file, frDemoPath, sizeof( clip.file ) );
	clip.in = qtrue;
	Com_Printf( "Film Room: clip starts here - [ ] mark the end, \\ saves it\n" );
}

static void FR_MarkOut_f( void )
{
	if ( !clip.in ) {
		Com_Printf( "demo_markout: mark the start first ( [ )\n" );
		return;
	}
	if ( FS_FTell( clc.demofile ) <= clip.inOffset ) {
		Com_Printf( "demo_markout: the end must come after the start\n" );
		return;
	}
	clip.outOffset = FS_FTell( clc.demofile );
	clip.outMs     = cl.snap.serverTime;
	clip.out       = qtrue;
	Com_Printf( "Film Room: clip ends here (%.1f s) - \\ saves it\n", ( clip.outMs - clip.inMs ) / 1000.0f );
}

static void FR_Export_f( void )
{
	char         name[MAX_QPATH], path[MAX_OSPATH], src[MAX_OSPATH];
	fileHandle_t in, out;
	int          len, left, n, end = -1;
	byte         chunk[16384];
	char         players[512], pov[MAX_NAME_LENGTH];
	qtime_t      t;

	if ( !clip.in || !clip.out ) {
		Com_Printf( "demo_export: mark the start ( [ ) and the end ( ] ) first\n" );
		return;
	}
	if ( Cmd_Argc() > 1 ) {
		Q_strncpyz( name, Cmd_Argv( 1 ), sizeof( name ) );
	} else {
		FR_AutoName( "clip_", name, sizeof( name ) );
	}
	Com_sprintf( path, sizeof( path ), "demos/%s.dm_%d", name, com_protocol->integer );
	Q_strncpyz( src, clip.file, sizeof( src ) );
	if ( !Q_stricmp( src, path ) ) {
		Com_Printf( "demo_export: pick another name than the demo playing\n" );
		return;
	}
	if ( FS_FOpenFileRead( src, &in, qtrue, qtrue ) <= 0 || !in ) {
		Com_Printf( "^1demo_export: couldn't read %s\n", src );
		return;
	}
	out = FS_FOpenFileWrite( path );
	if ( !out ) {
		FS_FCloseFile( in );
		Com_Printf( "^1demo_export: couldn't open %s\n", path );
		return;
	}
	FS_Write( clip.key, clip.keyLen, out );
	FS_Seek( in, clip.inOffset, FS_SEEK_SET );
	for ( left = clip.outOffset - clip.inOffset; left > 0; left -= n ) {
		n = left < (int)sizeof( chunk ) ? left : (int)sizeof( chunk );
		n = FS_Read( chunk, n, in );
		if ( n <= 0 ) {
			break;
		}
		FS_Write( chunk, n, out );
	}
	FS_FCloseFile( in );
	FS_Write( &end, 4, out );
	FS_Write( &end, 4, out );
	FS_FCloseFile( out );
	DemoAnimTab_Copy( src, path ); // HZM coop [bug-10330] the clip keeps its source's anim tables

	FR_Players( players, sizeof( players ) );
	FR_CleanName( Info_ValueForKey( FR_CS( CS_PLAYERS + clc.clientNum ), "name" ), pov, sizeof( pov ) );
	len = clip.outMs - clip.inMs;
	CL_FR_WriteInfo( path, "clip", FR_MapName(), Com_RealTime( &t ), len > 0 ? len : 0, players, pov );
	FR_Thumb( name );
	CL_DemoEd_ClipSaved( name );
	Com_Printf( "^2Film Room: saved the clip (%.1f s) -> %s\n", len / 1000.0f, path );
	Com_Printf( "^~^~^ FRCLIP file=%s ms=%d bytes=%d\n", path, len, clip.keyLen + clip.outOffset - clip.inOffset );
}

void CL_FR_ClipRange( int *inMs, int *outMs )
{
	*inMs  = clip.in ? clip.inMs : -1;
	*outMs = clip.out ? clip.outMs : -1;
}

/*
=================================================================
server demos: getdemo [last | name] (the Film Room's GET button while on a server)

The stock in-game download channel (CL_BeginDownload / svc_download), asked for "<gamedir>/demos/<name>.dmi"
then the demo itself; the server answers "@last" with its newest finished demo (sv_demo.c
SVR_ResolveDemoDownload). Saved as demos/srv_<server>_<demo>.*. While it downloads the server sends no
snapshots, so the game holds still for those seconds - the button says so.
=================================================================
*/
static struct {
	qboolean active;
	int      step;        // 0 = the .dmi, 1 = the demo
	char     remote[MAX_QPATH];
	char     local[MAX_QPATH];
	char     host[32];       // the server name part of local
} dl;

static void FR_DlStart( void )
{
	char ext[16], local[MAX_OSPATH], remote[MAX_OSPATH];

	// own buffers: va() rotates a few static ones and three in one call overwrite each other
	if ( dl.step == 0 ) {
		Q_strncpyz( ext, "dmi", sizeof( ext ) );
	} else {
		Com_sprintf( ext, sizeof( ext ), "dm_%d", com_protocol->integer );
	}
	Com_sprintf( local, sizeof( local ), "%s/demos/%s.%s", FS_GetCurrentGameDir(), dl.local, ext );
	Com_sprintf( remote, sizeof( remote ), "%s/demos/%s.%s", FS_GetCurrentGameDir(), dl.remote, ext );
	CL_BeginDownload( local, remote );
}

static void FR_GetDemo_f( void )
{
	char host[64], *p;

	if ( clc.state != CA_ACTIVE || clc.demoplaying || CL_RecordIsHost() ) {
		Com_Printf( "getdemo: only while you are on someone else's server\n" );
		return;
	}
	if ( dl.active || *clc.downloadTempName ) {
		Com_Printf( "getdemo: a download is already running\n" );
		return;
	}
	Q_strncpyz( dl.remote, Cmd_Argc() > 1 ? Cmd_Argv( 1 ) : "@last", sizeof( dl.remote ) );
	if ( !Q_stricmp( dl.remote, "last" ) ) {
		Q_strncpyz( dl.remote, "@last", sizeof( dl.remote ) );
	}
	Q_strncpyz( host, Info_ValueForKey( FR_CS( CS_SERVERINFO ), "sv_hostname" ), sizeof( host ) );
	Q_CleanStr( host );
	for ( p = host; *p; p++ ) {
		if ( !isalnum( (unsigned char)*p ) ) {
			*p = '_';
		}
	}
	host[24] = 0;
	{
		char name[MAX_QPATH];
		FR_AutoName( "srv_", name, sizeof( name ) );
		Com_sprintf( dl.local, sizeof( dl.local ), "%s_%s", host[0] ? host : "server", name + 4 );
		Q_strncpyz( dl.host, host[0] ? host : "server", sizeof( dl.host ) );
	}
	dl.active = qtrue;
	dl.step   = 0;
	Com_Printf( "^2Film Room: fetching the server's %s demo - the game holds still until it is in\n",
		!Q_stricmp( dl.remote, "@last" ) ? "latest" : dl.remote );
	FR_DlStart();
}

static void FR_DemoList_f( void )
{
	if ( clc.state != CA_ACTIVE || clc.demoplaying ) {
		Com_Printf( "demolist: only while you are on a server\n" );
		return;
	}
	CL_AddReliableCommand( "demolist", qfalse );
}

qboolean CL_FR_DownloadDone( void )
{
	if ( !dl.active ) {
		return qfalse;
	}
	if ( dl.step == 0 ) {
		dl.step = 1;
		FR_DlStart();
		return qtrue;
	}
	dl.active = qfalse;
	{
		char *buf = NULL;
		long  len = FS_ReadFileEx( va( "demos/%s.dm_%d", dl.local, com_protocol->integer ), NULL, qtrue );
		(void)buf;
		if ( len > 0 ) {
			// name it after what it holds (its .dmi), not after the map the server is on now
			char *ib = NULL, info[1024], nb[MAX_QPATH], map[64], date[32], *q;

			info[0] = 0;
			if ( FS_ReadFileEx( va( "demos/%s.dmi", dl.local ), (void **)&ib, qtrue ) > 0 && ib ) {
				Q_strncpyz( info, ib, sizeof( info ) );
				FS_FreeFile( ib );
			}
			Q_strncpyz( map, Info_ValueForKey( info, "maps" ), sizeof( map ) );
			if ( ( q = strchr( map, ' ' ) ) != NULL ) {
				*q = 0;
			}
			Q_strncpyz( date, Info_ValueForKey( info, "date" ), sizeof( date ) );
			for ( q = date; *q; q++ ) {
				if ( *q == ' ' ) {
					*q = '_';
				} else if ( *q == ':' ) {
					*q = '-';
				}
			}
			if ( map[0] && date[0] ) {
				Q_strncpyz( nb, dl.host, sizeof( nb ) );
				Q_strcat( nb, sizeof( nb ), va( "_%s_%s", date, map ) );
				FS_Rename( va( "demos/%s.dm_%d", dl.local, com_protocol->integer ), va( "demos/%s.dm_%d", nb, com_protocol->integer ) );
				FS_Rename( va( "demos/%s.dmi", dl.local ), va( "demos/%s.dmi", nb ) );
				Q_strncpyz( dl.local, nb, sizeof( dl.local ) );
			}
			Com_Printf( "^2Film Room: saved the server's demo -> demos/%s (%.1f MB) - it is under SERVER in the Film Room\n",
				dl.local, len / ( 1024.0 * 1024.0 ) );
		} else {
			Com_Printf( "^1Film Room: the server did not send a demo (it may have none, or sv_allowDemoDownload 0)\n" );
		}
		Com_Printf( "^~^~^ FRDL done file=demos/%s bytes=%ld\n", dl.local, len );
	}
	return qtrue;
}

/*
=================================================================
frame + init
=================================================================
*/
void CL_FR_Frame( void )
{
	static int last = -1;
	int        onServer = clc.state == CA_ACTIVE && !clc.demoplaying && !CL_RecordIsHost() ? 1 : 0;

	if ( s_refusedBox ) {
		s_refusedBox = qfalse;
		UI_ForceMenuOff( qtrue );
		UI_PushMenu( "errormessage" );
	}
	FR_RecordFrame();
	if ( onServer != last ) {
		last = onServer;
		Cvar_Set( "ui_frOnServer", onServer ? "1" : "0" );	// the Film Room shows GET THIS SERVER'S LAST MATCH
	}
	if ( dl.active && clc.state != CA_ACTIVE ) {
		dl.active = qfalse;
	}
}

void CL_FR_DemoStopped( void )
{
	FR_ClipClear();
	xps.pov = -1;
	FR_PipOff();   // [demo-pip]
}

/*
===========================================================================
HZM coop [v1.10.62] demo split screen

- (minus) steps through off, 2, 3 and 4 players: the screen splits into tiles, each one player's own eyes at the same
moment - side by side for two, a tall left tile and two on the right for three, quarters for four. The recorded
player comes first, then the others the demo carries (a server recording or a full recording carries everyone; a
plain recording has only the recorded player, and then there is nothing to split). gl2 only; in renders too (not the
tiled 4K / vertical presets). The HUD is off while the screen is split (it belongs to one player); each tile has its
player's name. The corner view (I) stands down meanwhile.
===========================================================================
*/
static cvar_t *demo_split;
static int     s_splitSlot[4], s_splitN;
static float   s_splitRect[4][4];

qboolean CL_FR_SplitOn( void )
{
	return ( demo_split && demo_split->integer >= 2 && clc.demoplaying && s_splitN >= 2 ) ? qtrue : qfalse;
}

static qboolean FR_EyeAt( int slot, vec3_t eye, vec3_t ang, float *fovOut )
{
	const clSnapshot_t  *a = NULL, *b = NULL, *s;
	const playerState_t *pa, *pb;
	int                  ma = -1, mb = -1, k, m, i;
	float                f, fov;
	vec3_t               eb;

	for ( k = 0; k < PACKET_BACKUP; k++ ) {
		m = cl.snap.messageNum - k;
		s = &cl.snapshots[m & PACKET_MASK];
		if ( !s->valid || s->messageNum != m ) {
			continue;
		}
		if ( s->serverTime > cl.serverTime ) {
			b = s; mb = m;
			continue;
		}
		a = s; ma = m;
		break;
	}
	if ( !a ) {
		a = b; ma = mb; b = NULL;
	}
	pa = a ? FR_PipPs( ma, a, slot ) : NULL;
	pb = b ? FR_PipPs( mb, b, slot ) : NULL;
	if ( !pa ) {
		pa = pb; pb = NULL;
	}
	if ( !pa ) {
		return qfalse;
	}
	VectorCopy( pa->origin, eye );
	eye[2] += pa->viewheight;
	VectorCopy( pa->viewangles, ang );
	fov = pa->fov;
	if ( pb && b->serverTime > a->serverTime ) {
		f = (float)( cl.serverTime - a->serverTime ) / (float)( b->serverTime - a->serverTime );
		f = f < 0.0f ? 0.0f : ( f > 1.0f ? 1.0f : f );
		VectorCopy( pb->origin, eb );
		eb[2] += pb->viewheight;
		if ( Distance( eye, eb ) < 128.0f ) {
			for ( i = 0; i < 3; i++ ) {
				eye[i] += ( eb[i] - eye[i] ) * f;
				ang[i] = LerpAngle( ang[i], pb->viewangles[i], f );
			}
			fov += ( pb->fov - fov ) * f;
		}
	}
	*fovOut = ( fov < 10.0f || fov > 160.0f ) ? 80.0f : fov;
	return qtrue;
}

static void FR_SplitClear( void )
{
	int k;
	for ( k = 0; k < 4; k++ ) {
		const char *n = va( "demo_split%d", k + 1 );
		if ( Cvar_VariableString( n )[0] ) {
			Cvar_Set( n, "" );
		}
	}
	s_splitN = 0;
}

// once a frame, beside CL_FR_PipFrame: the tiles' eyes
void CL_FR_SplitFrame( void )
{
	static const float lay[5][4][4] = {
		{ { 0 } }, { { 0 } },
		{ { 0, 0, 0.5f, 1 }, { 0.5f, 0, 0.5f, 1 } },
		{ { 0, 0, 0.5f, 1 }, { 0.5f, 0, 0.5f, 0.5f }, { 0.5f, 0.5f, 0.5f, 0.5f } },
		{ { 0, 0, 0.5f, 0.5f }, { 0.5f, 0, 0.5f, 0.5f }, { 0, 0.5f, 0.5f, 0.5f }, { 0.5f, 0.5f, 0.5f, 0.5f } },
	};
	int    c[MAX_CLIENTS], n, want, k;
	vec3_t eye, ang;
	float  fov;

	if ( !demo_split || demo_split->integer < 2 || !clc.demoplaying || !cl.snap.valid || CL_DemoPhoto_Active( ) || CL_DemoRender_Tiling( ) ) {
		if ( s_splitN ) {
			FR_SplitClear( );
		}
		return;
	}
	want = demo_split->integer > 4 ? 4 : demo_split->integer;
	n    = FR_PipCandidates( c );
	if ( n < 2 ) {
		if ( s_splitN ) {
			FR_SplitClear( );
		}
		return; // only one player's eyes in this demo
	}
	if ( want > n ) {
		want = n;
	}
	s_splitN = want;
	for ( k = 0; k < 4; k++ ) {
		const char *cv = va( "demo_split%d", k + 1 );
		if ( k < want && FR_EyeAt( c[k], eye, ang, &fov ) ) {
			s_splitSlot[k] = c[k];
			memcpy( s_splitRect[k], lay[want][k], sizeof( s_splitRect[k] ) );
			Cvar_Set( cv, va( "%d %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.4f %.4f %.4f %.4f", c[k], eye[0], eye[1], eye[2], ang[0], ang[1], ang[2], fov,
			                  lay[want][k][0], lay[want][k][1], lay[want][k][2], lay[want][k][3] ) );
		} else {
			s_splitSlot[k] = -1;
			if ( Cvar_VariableString( cv )[0] ) {
				Cvar_Set( cv, "" );
			}
		}
	}
}

// the tiles' names and the lines between them (2D, renders too)
void CL_FR_SplitDraw( void )
{
	static fontheader_t *font;
	float                W = (float)cls.glconfig.vidWidth, H = (float)cls.glconfig.vidHeight, k = H / 720.0f;
	vec4_t               line = { 0.02f, 0.02f, 0.03f, 1.0f }, gold = { 1.0f, 0.86f, 0.52f, 1.0f }, sh = { 0, 0, 0, 0.7f };
	vec2_t               sc;
	int                  i;
	if ( !CL_FR_SplitOn( ) ) {
		return;
	}
	if ( !font ) {
		font = re.LoadFont( "verdana-14" );
	}
	re.SetColor( line );
	for ( i = 0; i < s_splitN; i++ ) {
		float x = s_splitRect[i][0] * W, y = s_splitRect[i][1] * H, w = s_splitRect[i][2] * W, h = s_splitRect[i][3] * H;
		re.DrawBox( x + w - 1.5f * k, y, 3.0f * k, h );   // the seams
		re.DrawBox( x, y + h - 1.5f * k, w, 3.0f * k );
	}
	sc[0] = sc[1] = k * 0.8f;
	for ( i = 0; i < s_splitN && font; i++ ) {
		char        nb[64], *cut;
		const char *nm;
		float       x = s_splitRect[i][0] * W + 10.0f * k, y = s_splitRect[i][1] * H + 8.0f * k;
		if ( s_splitSlot[i] < 0 ) {
			continue;
		}
		nm = Info_ValueForKey( cl.gameState.stringData + cl.gameState.stringOffsets[CS_PLAYERS + s_splitSlot[i]], "name" );
		Q_strncpyz( nb, nm, sizeof( nb ) );
		if ( ( cut = strstr( nb, " ," ) ) ) {
			*cut = 0; // the key-bind bus suffix
		}
		re.SetColor( sh );
		re.DrawString( font, nb, ( x + 1.0f ) / sc[0], ( y + 1.0f ) / sc[1], -1, sc );
		re.SetColor( gold );
		re.DrawString( font, nb, x / sc[0], y / sc[1], -1, sc );
	}
	re.SetColor( NULL );
}

static void FR_Split_f( void )
{
	const char *a = Cmd_Argv( 1 );
	int         n = !a[0] || !Q_stricmp( a, "next" ) ? ( demo_split->integer < 2 ? 2 : demo_split->integer >= 4 ? 0 : demo_split->integer + 1 ) : atoi( a );
	int         c[MAX_CLIENTS], have = cl.snap.valid ? FR_PipCandidates( c ) : 0;
	n = n < 2 ? 0 : ( n > 4 ? 4 : n );
	Cvar_Set( "demo_split", va( "%d", n ) );
	Cvar_Set( "demo_splitName", n ? va( "%d players", n ) : "off" );
	if ( n && have < 2 ) {
		CL_DemoEd_Toast( "SPLIT SCREEN   this demo has only one player's eyes (record with cl_recordFull 1, or a server recording)" );
	} else {
		CL_DemoEd_Toast( n ? va( "SPLIT SCREEN   %d players%s   ( - again: more, then off)", n < have ? n : have, n > have ? va( " (the demo has %d)", have ) : "" ) : "SPLIT SCREEN   off" );
	}
	Com_Printf( "^~^~^ DEMOSPLIT %d (players in the demo %d)\n", n, have );
}

void CL_FR_Init( void )
{
	{
		static const demoMenuItem_t it = { "Picture", "Split screen (off / 2 / 3 / 4 players)", "-", DMK_ACTION, "demo_splitName", "demo_split next", 0, 0, 0, NULL };
		demo_split = Cvar_Get( "demo_split", "0", 0 );
		Cvar_Get( "demo_splitName", "off", CVAR_ROM );
		Cmd_AddCommand( "demo_split", FR_Split_f );
		CL_DemoMenu_Add( &it );
	}
	cl_replay = Cvar_Get( "cl_replay", "120", CVAR_ARCHIVE );
	Cmd_AddCommand( "savereplay", FR_SaveReplay_f );
	Cmd_AddCommand( "demo_pov", FR_Pov_f );
	pip.cv     = Cvar_Get( "demo_pip", "", CVAR_ROM );          // [demo-pip] published each frame, read by cgame + gl2
	pip.corner = Cvar_Get( "demo_pipCorner", "1", CVAR_ARCHIVE );
	pip.size   = Cvar_Get( "demo_pipSize", "0.3", CVAR_ARCHIVE );
	Cmd_AddCommand( "demo_pip", FR_Pip_f );
	Cmd_AddCommand( "demo_markin", FR_MarkIn_f );
	Cmd_AddCommand( "demo_markout", FR_MarkOut_f );
	Cmd_AddCommand( "demo_export", FR_Export_f );
	Cmd_AddCommand( "getdemo", FR_GetDemo_f );
	Cmd_AddCommand( "demolist", FR_DemoList_f );
}
