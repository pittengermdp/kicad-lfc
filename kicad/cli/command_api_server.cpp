/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 * @author Jon Evans <jon@craftyjon.com>
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <csignal>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>

#include <api/api_handler_common.h>
#include <api/api_server.h>
#include <cli/exit_codes.h>
#include <lib_id.h>
#include <settings/settings_manager.h>
#include <wildcards_and_files_ext.h>
#include <wx/app.h>
#include <wx/crt.h>
#include <wx/filename.h>

#include "command_api_server.h"

#define ARG_PATH "path"
#define ARG_SOCKET "--socket"


std::atomic_bool g_apiServerExitRequested{ false };

void apiServerSignalHandler( int )
{
    g_apiServerExitRequested.store( true );
}


CLI::API_SERVER_COMMAND::API_SERVER_COMMAND() :
        COMMAND( "api-server" )
{
    m_argParser.add_description( UTF8STDSTR( _( "Run the KiCad IPC API server in headless mode" ) ) );

    m_argParser.add_argument( ARG_PATH )
            .default_value( std::string() )
            .nargs( argparse::nargs_pattern::optional )
            .help( UTF8STDSTR( _( "Optional path to a .kicad_pro, .kicad_pcb, or .kicad_sch file to pre-load" ) ) )
            .metavar( "PROJECT_OR_FILE" );

    m_argParser.add_argument( ARG_SOCKET )
            .default_value( std::string() )
            .help( UTF8STDSTR( _( "Override API socket path" ) ) )
            .metavar( "SOCKET_PATH" );
}


int CLI::API_SERVER_COMMAND::doPerform( KIWAY& aKiway )
{
    using namespace kiapi::common;

    // The loop below drains wx events; without a wake it would only see a queued request after
    // its next sleep tick, adding up to 10 ms to every round-trip. The transport thread notifies
    // this condition variable the moment a request is queued (docs/49 P13). Declared BEFORE the
    // server so they outlive it: the server's destructor stops the transport thread, and a
    // callback firing into a destroyed mutex would be undefined.
    std::mutex              wakeMutex;
    std::condition_variable wakeCv;
    bool                    requestQueued = false;

    std::unique_ptr<KICAD_API_SERVER> server = std::make_unique<KICAD_API_SERVER>( false );
    API_HANDLER_COMMON                commonHandler;

    server->SetRequestQueuedCallback( [&]()
            {
                {
                    std::lock_guard<std::mutex> lock( wakeMutex );
                    requestQueued = true;
                }
                wakeCv.notify_one();
            } );

    wxString socketPath = wxString::FromUTF8( m_argParser.get<std::string>( ARG_SOCKET ) );

    if( !socketPath.IsEmpty() )
        server->SetSocketPath( socketPath );

    types::DocumentType openDocumentType = types::DOCTYPE_UNKNOWN;
    KIWAY::FACE_T       openFace = KIWAY::FACE_PCB;
    wxFileName          openProjectPath;

    auto faceForDocument = []( types::DocumentType aType ) -> KIWAY::FACE_T
    {
        switch( aType )
        {
        case types::DOCTYPE_SCHEMATIC:  return KIWAY::FACE_SCH;
        case types::DOCTYPE_PCB:        return KIWAY::FACE_PCB;
        case types::DOCTYPE_FOOTPRINT: return KIWAY::FACE_PCB;
        case types::DOCTYPE_SYMBOL:     return KIWAY::FACE_SCH;
        default:                        return KIWAY::KIWAY_FACE_COUNT;
        }
    };

    auto docFileExtension = []( types::DocumentType aType ) -> std::string
    {
        switch( aType )
        {
        case types::DOCTYPE_SCHEMATIC:  return FILEEXT::KiCadSchematicFileExtension;
        case types::DOCTYPE_PCB:        return FILEEXT::KiCadPcbFileExtension;
        default:                        return "";
        }
    };

    auto closeCurrentDocument = [&]()
    {
        if( openDocumentType != types::DOCTYPE_UNKNOWN )
        {
            wxString docFileName;

            if( openDocumentType == types::DOCTYPE_PCB || openDocumentType == types::DOCTYPE_SCHEMATIC )
            {
                wxFileName docPath( openProjectPath );
                docPath.SetExt( docFileExtension( openDocumentType ) );
                docFileName = docPath.GetFullName();
            }

            wxString error;
            aKiway.ProcessApiCloseDocument( openFace, docFileName, server.get(), &error );
        }

        openProjectPath.Clear();
        openDocumentType = types::DOCTYPE_UNKNOWN;
    };

    auto openDocument = [&]( const commands::OpenDocument& aRequest )
            -> HANDLER_RESULT<commands::OpenDocumentResponse>
    {
        types::DocumentType requestType = aRequest.type();

        if( requestType != types::DOCTYPE_PCB && requestType != types::DOCTYPE_SCHEMATIC
            && requestType != types::DOCTYPE_PROJECT && requestType != types::DOCTYPE_FOOTPRINT
            && requestType != types::DOCTYPE_SYMBOL )
        {
            ApiResponseStatus e;
            e.set_status( ApiStatusCode::AS_UNIMPLEMENTED );
            e.set_error_message( "Only PCB, schematic, symbol, footprint, and project document types are supported" );
            return tl::unexpected( e );
        }

        wxString inputPath = wxString::FromUTF8( aRequest.path() );

        if( inputPath.IsEmpty() )
        {
            ApiResponseStatus e;
            e.set_status( ApiStatusCode::AS_BAD_REQUEST );
            e.set_error_message( "OpenDocument requires a non-empty path" );
            return tl::unexpected( e );
        }

        closeCurrentDocument();

        KIWAY::FACE_T face = faceForDocument( requestType );
        wxString      error;

        if( face == KIWAY::KIWAY_FACE_COUNT )
        {
            ApiResponseStatus e;
            e.set_status( ApiStatusCode::AS_BAD_REQUEST );
            e.set_error_message( "unsupported document type" );
            return tl::unexpected( e );
        }

        wxFileName projectPath;
        wxString   openPath;

        projectPath = wxFileName( inputPath );

        // TODO(JE) if the API client just gives a project path rather than sch/board,
        // we won't dispatch correctly.  We could instead try both handlers until one
        // succeeds, like we do with other API calls.

        projectPath.SetExt( FILEEXT::ProjectFileExtension );
        projectPath.MakeAbsolute();
        openPath = projectPath.GetFullPath();

        bool opened;

        if( requestType == types::DOCTYPE_SYMBOL )
        {
            // A symbol open needs the LIB_ID (nickname:entry_name) that names the library entry,
            // in addition to the project path that resolves the nickname. path alone (used for
            // whole-document opens) can't name a single symbol.
            if( !aRequest.has_lib_id() )
            {
                ApiResponseStatus e;
                e.set_status( ApiStatusCode::AS_BAD_REQUEST );
                e.set_error_message( "Opening a symbol requires lib_id (library_nickname + entry_name)" );
                return tl::unexpected( e );
            }

            wxString libId = wxString::FromUTF8( aRequest.lib_id().library_nickname() )
                             + wxT( ":" )
                             + wxString::FromUTF8( aRequest.lib_id().entry_name() );

            opened = aKiway.ProcessApiOpenSymbol( face, openPath, libId, server.get(), &error );
        }
        else if( requestType == types::DOCTYPE_FOOTPRINT )
        {
            // A footprint open needs the LIB_ID (nickname:entry_name), same as a symbol, plus the
            // project path that resolves the nickname via the footprint-library table.
            if( !aRequest.has_lib_id() )
            {
                ApiResponseStatus e;
                e.set_status( ApiStatusCode::AS_BAD_REQUEST );
                e.set_error_message( "Opening a footprint requires lib_id (library_nickname + entry_name)" );
                return tl::unexpected( e );
            }

            wxString libId = wxString::FromUTF8( aRequest.lib_id().library_nickname() )
                             + wxT( ":" )
                             + wxString::FromUTF8( aRequest.lib_id().entry_name() );

            opened = aKiway.ProcessApiOpenFootprint( face, openPath, libId, server.get(), &error );
        }
        else
        {
            opened = aKiway.ProcessApiOpenDocument( face, openPath, server.get(), &error );
        }

        if( !opened )
        {
            ApiResponseStatus e;
            e.set_status( ApiStatusCode::AS_BAD_REQUEST );
            e.set_error_message( error.ToStdString() );
            return tl::unexpected( e );
        }

        openProjectPath = projectPath;
        openDocumentType = requestType;
        openFace = face;

        commands::OpenDocumentResponse response;
        types::DocumentSpecifier*      doc = response.mutable_document();
        PROJECT&                       project = Pgm().GetSettingsManager().Prj();

        doc->set_type( openDocumentType );

        if( openDocumentType == types::DOCTYPE_PCB )
        {
            wxFileName boardPath( openProjectPath );
            boardPath.SetExt( FILEEXT::KiCadPcbFileExtension );
            doc->set_board_filename( boardPath.GetFullName().ToStdString() );
        }
        else if( openDocumentType == types::DOCTYPE_SCHEMATIC )
        {
            // TODO(JE) stateful sheet path handling?
        }
        else if( openDocumentType == types::DOCTYPE_SYMBOL )
        {
            doc->mutable_lib_id()->CopyFrom( aRequest.lib_id() );
        }
        else if( openDocumentType == types::DOCTYPE_FOOTPRINT )
        {
            doc->mutable_lib_id()->CopyFrom( aRequest.lib_id() );
        }

        doc->mutable_project()->set_name( project.GetProjectName().ToUTF8() );
        doc->mutable_project()->set_path( project.GetProjectPath().ToUTF8() );

        return response;
    };

    auto closeDocument =
            [&]( const commands::CloseDocument& aRequest ) -> HANDLER_RESULT<google::protobuf::Empty>
    {
        if( openDocumentType == types::DOCTYPE_UNKNOWN )
        {
            ApiResponseStatus e;
            e.set_status( ApiStatusCode::AS_BAD_REQUEST );
            e.set_error_message( "No document is currently open" );
            return tl::unexpected( e );
        }

        if( aRequest.has_document() )
        {
            if( aRequest.document().type() != openDocumentType )
            {
                ApiResponseStatus e;
                e.set_status( ApiStatusCode::AS_BAD_REQUEST );
                e.set_error_message( "Requested document type does not match the open document" );
                return tl::unexpected( e );
            }

            wxFileName expectedPath( openProjectPath );
            expectedPath.SetExt( docFileExtension( openDocumentType ) );

            wxString requestedName;

            if( openDocumentType == types::DOCTYPE_PCB
                && !aRequest.document().board_filename().empty() )
            {
                requestedName = wxString::FromUTF8( aRequest.document().board_filename() );
            }
            else if( openDocumentType == types::DOCTYPE_SCHEMATIC
                     && !aRequest.document().project().path().empty() )
            {
                requestedName = wxString::FromUTF8( aRequest.document().project().name() )
                                + FILEEXT::KiCadSchematicFileExtension;
            }

            if( !requestedName.IsEmpty() && expectedPath.GetFullName() != requestedName )
            {
                ApiResponseStatus e;
                e.set_status( ApiStatusCode::AS_BAD_REQUEST );
                e.set_error_message( "Requested document does not match the open document" );
                return tl::unexpected( e );
            }
        }

        wxString docFileName;

        if( openDocumentType == types::DOCTYPE_PCB || openDocumentType == types::DOCTYPE_SCHEMATIC )
        {
            wxFileName expectedPath( openProjectPath );
            expectedPath.SetExt( docFileExtension( openDocumentType ) );
            docFileName = expectedPath.GetFullName();
        }

        wxString error;

        if( !aKiway.ProcessApiCloseDocument( openFace, docFileName, server.get(), &error ) )
        {
            ApiResponseStatus e;
            e.set_status( ApiStatusCode::AS_BAD_REQUEST );
            e.set_error_message( error.ToStdString() );
            return tl::unexpected( e );
        }

        openProjectPath.Clear();
        openDocumentType = types::DOCTYPE_UNKNOWN;

        return google::protobuf::Empty();
    };

    commonHandler.SetOpenDocumentHandler( openDocument );
    commonHandler.SetCloseDocumentHandler( closeDocument );

    server->RegisterHandler( &commonHandler );
    server->Start();

    if( !server->Running() )
    {
        wxFprintf( stderr, _( "Failed to start API server\n" ) );
        return EXIT_CODES::ERR_UNKNOWN;
    }

    wxString preloadPath = wxString::FromUTF8( m_argParser.get<std::string>( ARG_PATH ) );

    if( !preloadPath.IsEmpty() )
    {
        using namespace kiapi::common;

        wxFileName preloadFile( preloadPath );
        types::DocumentType preloadType = types::DOCTYPE_PROJECT;

        if( preloadFile.GetExt() == FILEEXT::KiCadSchematicFileExtension )
            preloadType = types::DOCTYPE_SCHEMATIC;
        else if( preloadFile.GetExt() == FILEEXT::KiCadPcbFileExtension )
            preloadType = types::DOCTYPE_PCB;

        commands::OpenDocument request;
        request.set_type( preloadType );
        request.set_path( preloadPath.ToStdString() );

        auto preloadResult = openDocument( request );

        if( !preloadResult )
        {
            wxFprintf( stderr, "%s\n", preloadResult.error().error_message() );
            server->DeregisterHandler( &commonHandler );
            return EXIT_CODES::ERR_ARGS;
        }
    }

    server->SetReadyToReply( true );

    wxString listenPath = wxString::FromUTF8( server->SocketPath() );
    wxFprintf( stdout, "KiCad API server listening at %s\n", listenPath );

    // Readiness is observable, not probed: this line is printed only after the preload loaded and
    // SetReadyToReply(true), so a driver can wait on it instead of polling a stage. stdout is
    // fully buffered when redirected to a file — flush, or the line sits in the buffer while the
    // driver waits (docs/49 P3).
    fflush( stdout );

    auto oldSigInt = std::signal( SIGINT, apiServerSignalHandler );
#ifdef SIGTERM
    auto oldSigTerm = std::signal( SIGTERM, apiServerSignalHandler );
#endif

    g_apiServerExitRequested.store( false );

    while( !g_apiServerExitRequested.load() )
    {
        wxTheApp->ProcessPendingEvents();

        // Woken by an arriving request; the 10 ms ceiling keeps other wx events (and the exit
        // flag) flowing when nothing arrives. Replaces a blind wxMilliSleep(10) that charged
        // every request up to a tick of latency.
        std::unique_lock<std::mutex> lock( wakeMutex );
        wakeCv.wait_for( lock, std::chrono::milliseconds( 10 ), [&]{ return requestQueued; } );
        requestQueued = false;
    }

    std::signal( SIGINT, oldSigInt );
#ifdef SIGTERM
    std::signal( SIGTERM, oldSigTerm );
#endif

    wxFprintf( stdout, "Shutting down\n" );

    closeCurrentDocument();
    server->DeregisterHandler( &commonHandler );

    return EXIT_CODES::OK;
}
