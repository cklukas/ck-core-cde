/*
 * CDE - Common Desktop Environment
 *
 * portal_print_notify_capture.c:
 *   1. org.freedesktop.impl.portal.Print (PreparePrint + Print routing into
 *      libDtPrint's CUPS/IPP pipeline and Print-to-File PDF output).
 *   2. org.freedesktop.impl.portal.Notification (AddNotification,
 *      RemoveNotification, ActionInvoked bridged to org.freedesktop.Notifications
 *      / ck-status).
 *   3. org.freedesktop.impl.portal.InputCapture (CreateSession, GetZones,
 *      SetPointerBarriers, Enable, Disable, Release, ConnectToEIS, and
 *      Activated/Deactivated/Disabled/ZonesChanged signals for software KVM).
 */

#define _GNU_SOURCE
#include "dtportal.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <Dt/Print.h>
#include <Xm/Form.h>
#include <Xm/LabelG.h>
#include <Xm/List.h>
#include <Xm/MessageB.h>
#include <Xm/TextF.h>

/* =========================================================================
 * 1. Print Portal (org.freedesktop.impl.portal.Print)
 * ========================================================================= */

static DtPrintPaperSize paper_name_to_enum(const char *paper) {
    if (!paper || !paper[0]) return DtPRINT_PAPER_LETTER;
    if (strcasecmp(paper, "A4") == 0 || strcasestr(paper, "iso_a4") != NULL)
        return DtPRINT_PAPER_A4;
    if (strcasecmp(paper, "Legal") == 0 || strcasestr(paper, "na_legal") != NULL)
        return DtPRINT_PAPER_LEGAL;
    if (strcasecmp(paper, "Executive") == 0 || strcasestr(paper, "executive") != NULL)
        return DtPRINT_PAPER_EXECUTIVE;
    if (strcasecmp(paper, "B5") == 0 || strcasestr(paper, "b5") != NULL)
        return DtPRINT_PAPER_B5;
    return DtPRINT_PAPER_LETTER;
}

static DtPrintDuplexMode duplex_name_to_enum(const char *duplex) {
    if (!duplex || !duplex[0]) return DtPRINT_DUPLEX_NONE;
    if (strcasecmp(duplex, "vertical") == 0 ||
        strcasecmp(duplex, "two-sided-long-edge") == 0 ||
        strcasecmp(duplex, "long-edge") == 0) {
        return DtPRINT_DUPLEX_LONG_EDGE;
    }
    if (strcasecmp(duplex, "horizontal") == 0 ||
        strcasecmp(duplex, "two-sided-short-edge") == 0 ||
        strcasecmp(duplex, "short-edge") == 0) {
        return DtPRINT_DUPLEX_SHORT_EDGE;
    }
    return DtPRINT_DUPLEX_NONE;
}

static bool copy_file_path(const char *src_path, const char *dst_path) {
    int in_fd = open(src_path, O_RDONLY | O_CLOEXEC);
    if (in_fd < 0) return false;
    int out_fd = open(dst_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out_fd < 0) {
        close(in_fd);
        return false;
    }
    char buf[8192];
    bool ok = true;
    for (;;) {
        ssize_t r = read(in_fd, buf, sizeof(buf));
        if (r == 0) break;
        if (r < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        size_t off = 0;
        while (off < (size_t)r) {
            ssize_t w = write(out_fd, buf + off, (size_t)r - off);
            if (w < 0) {
                if (errno == EINTR) continue;
                ok = false;
                break;
            }
            off += (size_t)w;
        }
        if (!ok) break;
    }
    close(out_fd);
    close(in_fd);
    return ok;
}

static bool stage_fd_to_temp_pdf(int src_fd, char *out_path, size_t out_cap) {
    if (src_fd < 0 || !out_path || out_cap < 32) return false;
    const char *dir = getenv("XDG_RUNTIME_DIR");
    if (!dir || dir[0] != '/') dir = getenv("TMPDIR");
    if (!dir || dir[0] != '/') dir = "/var/tmp";
    int n = snprintf(out_path, out_cap, "%s/dtportal-print-XXXXXX", dir);
    if (n <= 0 || (size_t)n >= out_cap) return false;

    int dst_fd = mkostemp(out_path, O_CLOEXEC);
    if (dst_fd < 0) return false;

    /* Seek to start if seekable so pre-positioned fds still read completely */
    (void)lseek(src_fd, 0, SEEK_SET);

    char buf[8192];
    bool ok = true;
    for (;;) {
        ssize_t r = read(src_fd, buf, sizeof(buf));
        if (r == 0) break;
        if (r < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        size_t off = 0;
        while (off < (size_t)r) {
            ssize_t w = write(dst_fd, buf + off, (size_t)r - off);
            if (w < 0) {
                if (errno == EINTR) continue;
                ok = false;
                break;
            }
            off += (size_t)w;
        }
        if (!ok) break;
    }
    close(dst_fd);
    if (!ok) {
        unlink(out_path);
        out_path[0] = '\0';
    }
    return ok;
}

static bool submit_staged_print_job(
    const char *staged_pdf,
    const char *printer,
    const char *output_uri,
    const char *paper,
    const char *duplex,
    const char *orientation,
    const char *page_range,
    int copies,
    const char *title,
    char *err_buf,
    size_t err_cap
) {
    if (!staged_pdf || !staged_pdf[0]) {
        snprintf(err_buf, err_cap, "No staged print document");
        return false;
    }

    /* 1. Print to File via output-uri (file://...) */
    if (output_uri && strncmp(output_uri, "file://", 7) == 0) {
        gchar *dest_path = g_filename_from_uri(output_uri, NULL, NULL);
        if (!dest_path || !dest_path[0]) {
            g_free(dest_path);
            snprintf(err_buf, err_cap, "Invalid output-uri");
            return false;
        }
        bool copied = copy_file_path(staged_pdf, dest_path);
        if (!copied) {
            snprintf(err_buf, err_cap, "Failed to write output PDF: %s", dest_path);
        }
        g_free(dest_path);
        return copied;
    }

    DtPrintJobOptions opts;
    DtPrintInitJobOptions(&opts);
    opts.paper_size = paper_name_to_enum(paper);
    opts.duplex = duplex_name_to_enum(duplex);
    opts.copies = (copies > 0 && copies <= 999) ? copies : 1;
    opts.page_range = (page_range && page_range[0]) ? page_range : NULL;
    opts.job_title = (title && title[0]) ? title : "CDE Portal Print Job";

    /* 2. Hermetic test spool directory override (DTPORTAL_PRINT_SPOOL_DIR) */
    const char *spool_dir = getenv("DTPORTAL_PRINT_SPOOL_DIR");
    if (spool_dir && spool_dir[0]) {
        mkdir(spool_dir, 0755);
        static unsigned int s_spool_seq = 0;
        s_spool_seq++;
        char pdf_dst[PATH_MAX];
        char meta_dst[PATH_MAX];
        snprintf(pdf_dst, sizeof(pdf_dst), "%s/job-%u.pdf", spool_dir, s_spool_seq);
        snprintf(meta_dst, sizeof(meta_dst), "%s/job-%u.meta", spool_dir, s_spool_seq);
        if (!copy_file_path(staged_pdf, pdf_dst)) {
            snprintf(err_buf, err_cap, "Failed to write spool PDF");
            return false;
        }
        FILE *fp = fopen(meta_dst, "w");
        if (fp) {
            fprintf(fp,
                    "PRINTER=%s\nTITLE=%s\nCOPIES=%d\nPAPER=%s\n"
                    "DUPLEX=%s\nORIENTATION=%s\nPAGE_RANGE=%s\nPDF=%s\n",
                    (printer && printer[0]) ? printer : "default",
                    opts.job_title,
                    opts.copies,
                    DtPrintPaperIppMedia(opts.paper_size),
                    DtPrintDuplexIppSides(opts.duplex),
                    (orientation && orientation[0]) ? orientation : "portrait",
                    opts.page_range ? opts.page_range : "all",
                    pdf_dst);
            fclose(fp);
        }
        return true;
    }

    /* 3. Production libDtPrint CUPS/IPP submission */
    char target_printer[128] = {0};
    if (printer && printer[0] && strcasecmp(printer, "Print to File") != 0) {
        snprintf(target_printer, sizeof(target_printer), "%s", printer);
    } else if (!DtPrintDefaultCupsQueueName(target_printer, (int)sizeof(target_printer))) {
        snprintf(err_buf, err_cap, "No CUPS printer queue available");
        return false;
    }

    int job_id = 0;
    XtEnum rc = DtPrintSubmitCupsPdfJob(
        target_printer, staged_pdf, &opts, &job_id, err_buf, (int)err_cap
    );
    return (rc == DtPRINT_SUCCESS);
}

static uint32_t store_prepared_print_token(
    DtPortalCtx *ctx,
    const DtPortalRequest *req
) {
    if (!ctx || !req) return 0u;
    DtPortalPrintPrepared *slot = NULL;
    for (int i = 0; i < DTPORTAL_MAX_PRINT_TOKENS; ++i) {
        if (!ctx->print_tokens[i].in_use) {
            slot = &ctx->print_tokens[i];
            break;
        }
    }
    if (!slot) {
        slot = &ctx->print_tokens[0];
    }
    memset(slot, 0, sizeof(*slot));
    slot->in_use = true;
    ctx->next_print_token++;
    if (ctx->next_print_token == 0u) ctx->next_print_token = 1u;
    slot->token = ctx->next_print_token;
    snprintf(slot->app_id, sizeof(slot->app_id), "%s", req->app_id);
    snprintf(slot->printer, sizeof(slot->printer), "%s", req->print_printer);
    snprintf(slot->output_uri, sizeof(slot->output_uri), "%s", req->print_output_uri);
    snprintf(slot->paper, sizeof(slot->paper), "%s", req->print_paper);
    snprintf(slot->duplex, sizeof(slot->duplex), "%s", req->print_duplex);
    snprintf(slot->orientation, sizeof(slot->orientation), "%s", req->print_orientation);
    snprintf(slot->page_range, sizeof(slot->page_range), "%s", req->print_page_range);
    slot->copies = (req->print_copies > 0) ? req->print_copies : 1;
    return slot->token;
}

static DtPortalPrintPrepared *take_prepared_print_token(
    DtPortalCtx *ctx, uint32_t token, const char *app_id
) {
    if (!ctx || token == 0u) return NULL;
    const char *want_app = app_id ? app_id : "";
    for (int i = 0; i < DTPORTAL_MAX_PRINT_TOKENS; ++i) {
        if (ctx->print_tokens[i].in_use &&
            ctx->print_tokens[i].token == token &&
            strcmp(ctx->print_tokens[i].app_id, want_app) == 0) {
            return &ctx->print_tokens[i];
        }
    }
    return NULL;
}

static void read_print_dialog_widgets(DtPortalRequest *req, const char *override_arg) {
    if (!req) return;
    if (override_arg && override_arg[0]) {
        if (strncmp(override_arg, "file://", 7) == 0) {
            snprintf(req->print_output_uri, sizeof(req->print_output_uri), "%s", override_arg);
            snprintf(req->print_printer, sizeof(req->print_printer), "Print to File");
        } else {
            req->print_output_uri[0] = '\0';
            snprintf(req->print_printer, sizeof(req->print_printer), "%s", override_arg);
        }
        return;
    }
    if (req->print_printer_list) {
        int *pos_list = NULL;
        int pos_count = 0;
        if (XmListGetSelectedPos(req->print_printer_list, &pos_list, &pos_count) &&
            pos_list && pos_count > 0) {
            int idx = pos_list[0] - 1;
            if (idx >= 0 && idx < req->print_queue_count) {
                snprintf(req->print_printer, sizeof(req->print_printer),
                         "%s", req->print_queues[idx]);
            }
            XtFree((char *)pos_list);
        }
    }
    if (req->print_copies_text) {
        char *txt = XmTextFieldGetString(req->print_copies_text);
        if (txt) {
            int c = atoi(txt);
            if (c >= 1 && c <= 999) req->print_copies = c;
            XtFree(txt);
        }
    }
    if (req->print_file_text) {
        char *txt = XmTextFieldGetString(req->print_file_text);
        if (txt) {
            if (txt[0] == '\0') {
                req->print_output_uri[0] = '\0';
            } else if (strncmp(txt, "file://", 7) == 0) {
                snprintf(req->print_output_uri, sizeof(req->print_output_uri), "%s", txt);
            } else if (txt[0] == '/') {
                gchar *uri = g_filename_to_uri(txt, NULL, NULL);
                if (uri) {
                    snprintf(req->print_output_uri, sizeof(req->print_output_uri), "%s", uri);
                    g_free(uri);
                }
            }
            XtFree(txt);
        }
    }
}

static void complete_print_request(DtPortalRequest *req, uint32_t response, const char *override_arg) {
    if (!req || !req->in_use) return;
    GDBusMethodInvocation *inv = req->invocation;
    req->invocation = NULL;
    DtPortalCtx *ctx = req->ctx;

    GVariantBuilder results;
    g_variant_builder_init(&results, G_VARIANT_TYPE("a{sv}"));

    if (response == 0u) {
        read_print_dialog_widgets(req, override_arg);
        if (req->kind == DTPORTAL_REQ_PREPARE_PRINT) {
            uint32_t tok = store_prepared_print_token(ctx, req);
            GVariantBuilder settings;
            g_variant_builder_init(&settings, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&settings, "{sv}", "printer",
                                  g_variant_new_string(req->print_printer[0] ? req->print_printer : "default"));
            char copies_str[32];
            snprintf(copies_str, sizeof(copies_str), "%d", req->print_copies > 0 ? req->print_copies : 1);
            g_variant_builder_add(&settings, "{sv}", "n-copies", g_variant_new_string(copies_str));
            g_variant_builder_add(&settings, "{sv}", "duplex",
                                  g_variant_new_string(req->print_duplex[0] ? req->print_duplex : "simplex"));
            g_variant_builder_add(&settings, "{sv}", "orientation",
                                  g_variant_new_string(req->print_orientation[0] ? req->print_orientation : "portrait"));
            if (req->print_page_range[0]) {
                g_variant_builder_add(&settings, "{sv}", "print-pages", g_variant_new_string("ranges"));
                g_variant_builder_add(&settings, "{sv}", "page-ranges", g_variant_new_string(req->print_page_range));
            } else {
                g_variant_builder_add(&settings, "{sv}", "print-pages", g_variant_new_string("all"));
            }
            if (req->print_output_uri[0]) {
                g_variant_builder_add(&settings, "{sv}", "output-uri",
                                      g_variant_new_string(req->print_output_uri));
            }

            double pw_pt = 612.0, ph_pt = 792.0;
            DtPrintPaperDimensionsPt(paper_name_to_enum(req->print_paper), &pw_pt, &ph_pt);
            double pw_mm = pw_pt * 25.4 / 72.0;
            double ph_mm = ph_pt * 25.4 / 72.0;

            GVariantBuilder page_setup;
            g_variant_builder_init(&page_setup, G_VARIANT_TYPE("a{sv}"));
            const char *pname = req->print_paper[0] ? req->print_paper : "Letter";
            g_variant_builder_add(&page_setup, "{sv}", "PPDName", g_variant_new_string(pname));
            g_variant_builder_add(&page_setup, "{sv}", "Name", g_variant_new_string(pname));
            g_variant_builder_add(&page_setup, "{sv}", "DisplayName", g_variant_new_string(pname));
            g_variant_builder_add(&page_setup, "{sv}", "Width", g_variant_new_double(pw_mm));
            g_variant_builder_add(&page_setup, "{sv}", "Height", g_variant_new_double(ph_mm));
            g_variant_builder_add(&page_setup, "{sv}", "MarginTop", g_variant_new_double(12.7));
            g_variant_builder_add(&page_setup, "{sv}", "MarginBottom", g_variant_new_double(12.7));
            g_variant_builder_add(&page_setup, "{sv}", "MarginLeft", g_variant_new_double(12.7));
            g_variant_builder_add(&page_setup, "{sv}", "MarginRight", g_variant_new_double(12.7));
            g_variant_builder_add(&page_setup, "{sv}", "Orientation",
                                  g_variant_new_string(req->print_orientation[0] ? req->print_orientation : "portrait"));

            g_variant_builder_add(&results, "{sv}", "settings", g_variant_builder_end(&settings));
            g_variant_builder_add(&results, "{sv}", "page-setup", g_variant_builder_end(&page_setup));
            g_variant_builder_add(&results, "{sv}", "token", g_variant_new_uint32(tok));
        } else if (req->kind == DTPORTAL_REQ_PRINT) {
            char err_buf[256] = {0};
            if (!submit_staged_print_job(
                    req->print_staged_pdf,
                    req->print_printer,
                    req->print_output_uri,
                    req->print_paper,
                    req->print_duplex,
                    req->print_orientation,
                    req->print_page_range,
                    req->print_copies,
                    req->print_title,
                    err_buf,
                    sizeof(err_buf))) {
                response = 2u;
            }
        }
    }

    if (req->print_staged_pdf[0]) {
        unlink(req->print_staged_pdf);
        req->print_staged_pdf[0] = '\0';
    }

    if (inv) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(ua{sv})", response, &results));
    } else {
        g_variant_builder_clear(&results);
    }
    dtportal_free_request(req);
    dtportal_write_test_state(ctx);
}

static void on_print_dialog_ok(Widget w, XtPointer cd, XtPointer cbs) {
    (void)w; (void)cbs;
    complete_print_request((DtPortalRequest *)cd, 0u, NULL);
}

static void on_print_dialog_cancel(Widget w, XtPointer cd, XtPointer cbs) {
    (void)w; (void)cbs;
    complete_print_request((DtPortalRequest *)cd, 1u, NULL);
}

static void open_motif_print_dialog(DtPortalCtx *ctx, DtPortalRequest *req, const char *title) {
    XmString xtitle = XmStringCreateLocalized((char *)((title && title[0]) ? title : "CDE Print"));
    XmString xok = XmStringCreateLocalized("Print");
    XmString xcancel = XmStringCreateLocalized("Cancel");
    Arg args[8];
    Cardinal n = 0;
    XtSetArg(args[n], XmNdialogTitle, xtitle); n++;
    XtSetArg(args[n], XmNokLabelString, xok); n++;
    XtSetArg(args[n], XmNcancelLabelString, xcancel); n++;
    req->dialog = XmCreateMessageDialog(ctx->top_shell, "cdePrintDialog", args, n);
    XmStringFree(xtitle);
    XmStringFree(xok);
    XmStringFree(xcancel);
    req->shell = XtParent(req->dialog);

    Widget hbtn = XmMessageBoxGetChild(req->dialog, XmDIALOG_HELP_BUTTON);
    if (hbtn) XtUnmanageChild(hbtn);

    Widget form = XtVaCreateManagedWidget(
        "printForm", xmFormWidgetClass, req->dialog,
        XmNfractionBase, 100,
        NULL
    );

    /* Discover CUPS queues via libDtPrint + always offer Print to File */
    DtPrintCupsQueue queues[30];
    int nq = DtPrintDiscoverCupsQueues(queues, 30);
    req->print_queue_count = 0;
    int selected_pos = 1;

    for (int i = 0; i < nq && req->print_queue_count < 31; ++i) {
        snprintf(req->print_queues[req->print_queue_count],
                 sizeof(req->print_queues[0]), "%s", queues[i].name);
        if (req->print_printer[0] && strcmp(req->print_printer, queues[i].name) == 0) {
            selected_pos = req->print_queue_count + 1;
        } else if (!req->print_printer[0] && queues[i].is_default) {
            selected_pos = req->print_queue_count + 1;
            snprintf(req->print_printer, sizeof(req->print_printer), "%s", queues[i].name);
        }
        req->print_queue_count++;
    }
    if (req->print_queue_count == 0) {
        snprintf(req->print_queues[0], sizeof(req->print_queues[0]), "Print to File");
        req->print_queue_count = 1;
        if (!req->print_printer[0]) {
            snprintf(req->print_printer, sizeof(req->print_printer), "Print to File");
        }
    } else if (req->print_queue_count < 32) {
        snprintf(req->print_queues[req->print_queue_count],
                 sizeof(req->print_queues[0]), "Print to File");
        req->print_queue_count++;
    }

    XmString items[32];
    for (int i = 0; i < req->print_queue_count; ++i) {
        items[i] = XmStringCreateLocalized(req->print_queues[i]);
    }
    req->print_printer_list = XtVaCreateManagedWidget(
        "printerList", xmListWidgetClass, form,
        XmNitems, items,
        XmNitemCount, req->print_queue_count,
        XmNvisibleItemCount, 4,
        XmNselectionPolicy, XmSINGLE_SELECT,
        XmNtopAttachment, XmATTACH_FORM,
        XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM,
        NULL
    );
    for (int i = 0; i < req->print_queue_count; ++i) XmStringFree(items[i]);
    XmListSelectPos(req->print_printer_list, selected_pos, False);

    XmString xcop = XmStringCreateLocalized("Copies:");
    Widget cop_lbl = XtVaCreateManagedWidget(
        "copiesLabel", xmLabelGadgetClass, form,
        XmNlabelString, xcop,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, req->print_printer_list,
        XmNtopOffset, 8,
        XmNleftAttachment, XmATTACH_FORM,
        NULL
    );
    XmStringFree(xcop);

    char cbuf[16];
    snprintf(cbuf, sizeof(cbuf), "%d", req->print_copies > 0 ? req->print_copies : 1);
    req->print_copies_text = XtVaCreateManagedWidget(
        "copiesText", xmTextFieldWidgetClass, form,
        XmNvalue, cbuf,
        XmNcolumns, 6,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, req->print_printer_list,
        XmNtopOffset, 4,
        XmNleftAttachment, XmATTACH_WIDGET,
        XmNleftWidget, cop_lbl,
        XmNleftOffset, 8,
        NULL
    );

    XmString xfile = XmStringCreateLocalized("Output PDF (optional):");
    Widget file_lbl = XtVaCreateManagedWidget(
        "outputFileLabel", xmLabelGadgetClass, form,
        XmNlabelString, xfile,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, req->print_copies_text,
        XmNtopOffset, 8,
        XmNleftAttachment, XmATTACH_FORM,
        NULL
    );
    XmStringFree(xfile);

    req->print_file_text = XtVaCreateManagedWidget(
        "outputFileText", xmTextFieldWidgetClass, form,
        XmNvalue, req->print_output_uri,
        XmNcolumns, 28,
        XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, req->print_copies_text,
        XmNtopOffset, 4,
        XmNleftAttachment, XmATTACH_WIDGET,
        XmNleftWidget, file_lbl,
        XmNleftOffset, 8,
        XmNrightAttachment, XmATTACH_FORM,
        XmNbottomAttachment, XmATTACH_FORM,
        NULL
    );

    XtAddCallback(req->dialog, XmNokCallback, on_print_dialog_ok, req);
    XtAddCallback(req->dialog, XmNcancelCallback, on_print_dialog_cancel, req);
    XtManageChild(req->dialog);
    XFlush(ctx->dpy);
    dtportal_write_test_state(ctx);
}

void dtportal_handle_print(
    DtPortalCtx *ctx,
    const char *method_name,
    GVariant *parameters,
    GDBusMethodInvocation *invocation
) {
    if (strcmp(method_name, "PreparePrint") == 0) {
        const char *handle = NULL, *app_id = NULL, *parent_win = NULL, *title = NULL;
        GVariant *settings = NULL, *page_setup = NULL, *options = NULL;
        g_variant_get(parameters, "(&o&s&s&s@a{sv}@a{sv}@a{sv})",
                      &handle, &app_id, &parent_win, &title,
                      &settings, &page_setup, &options);
        (void)parent_win;

        DtPortalRequest *req = dtportal_alloc_request(
            ctx, DTPORTAL_REQ_PREPARE_PRINT, handle, app_id, invocation
        );
        if (!req) {
            g_variant_unref(settings);
            g_variant_unref(page_setup);
            g_variant_unref(options);
            GVariantBuilder empty;
            g_variant_builder_init(&empty, G_VARIANT_TYPE("a{sv}"));
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 2u, &empty));
            return;
        }

        snprintf(req->print_title, sizeof(req->print_title), "%s", title ? title : "Print");
        req->print_copies = 1;
        snprintf(req->print_paper, sizeof(req->print_paper), "Letter");
        snprintf(req->print_duplex, sizeof(req->print_duplex), "simplex");
        snprintf(req->print_orientation, sizeof(req->print_orientation), "portrait");

        const char *sv = NULL;
        if (g_variant_lookup(settings, "printer", "&s", &sv) && sv && sv[0]) {
            snprintf(req->print_printer, sizeof(req->print_printer), "%s", sv);
        }
        if (g_variant_lookup(settings, "n-copies", "&s", &sv) && sv && sv[0]) {
            int c = atoi(sv);
            if (c >= 1 && c <= 999) req->print_copies = c;
        }
        if (g_variant_lookup(settings, "duplex", "&s", &sv) && sv && sv[0]) {
            snprintf(req->print_duplex, sizeof(req->print_duplex), "%s", sv);
        }
        if (g_variant_lookup(settings, "orientation", "&s", &sv) && sv && sv[0]) {
            snprintf(req->print_orientation, sizeof(req->print_orientation), "%s", sv);
        }
        if (g_variant_lookup(settings, "page-ranges", "&s", &sv) && sv && sv[0]) {
            snprintf(req->print_page_range, sizeof(req->print_page_range), "%s", sv);
        }
        if (g_variant_lookup(settings, "output-uri", "&s", &sv) && sv && sv[0]) {
            snprintf(req->print_output_uri, sizeof(req->print_output_uri), "%s", sv);
        }
        if (g_variant_lookup(page_setup, "PPDName", "&s", &sv) && sv && sv[0]) {
            snprintf(req->print_paper, sizeof(req->print_paper), "%s", sv);
        } else if (g_variant_lookup(page_setup, "Name", "&s", &sv) && sv && sv[0]) {
            snprintf(req->print_paper, sizeof(req->print_paper), "%s", sv);
        }
        if (g_variant_lookup(page_setup, "Orientation", "&s", &sv) && sv && sv[0]) {
            snprintf(req->print_orientation, sizeof(req->print_orientation), "%s", sv);
        }

        g_variant_unref(settings);
        g_variant_unref(page_setup);
        g_variant_unref(options);

        open_motif_print_dialog(ctx, req, title);
        return;
    }

    if (strcmp(method_name, "Print") == 0) {
        const char *handle = NULL, *app_id = NULL, *parent_win = NULL, *title = NULL;
        gint32 fd_idx = -1;
        GVariant *options = NULL;
        g_variant_get(parameters, "(&o&s&s&sh@a{sv})",
                      &handle, &app_id, &parent_win, &title, &fd_idx, &options);
        (void)parent_win;

        GDBusMessage *msg = g_dbus_method_invocation_get_message(invocation);
        GUnixFDList *fd_list = msg ? g_dbus_message_get_unix_fd_list(msg) : NULL;
        int doc_fd = -1;
        if (fd_list && fd_idx >= 0 && fd_idx < g_unix_fd_list_get_length(fd_list)) {
            doc_fd = g_unix_fd_list_get(fd_list, fd_idx, NULL);
        }

        if (doc_fd < 0) {
            g_variant_unref(options);
            GVariantBuilder empty;
            g_variant_builder_init(&empty, G_VARIANT_TYPE("a{sv}"));
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 2u, &empty));
            return;
        }

        char staged[1024] = {0};
        bool staged_ok = stage_fd_to_temp_pdf(doc_fd, staged, sizeof(staged));
        close(doc_fd);
        if (!staged_ok) {
            g_variant_unref(options);
            GVariantBuilder empty;
            g_variant_builder_init(&empty, G_VARIANT_TYPE("a{sv}"));
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 2u, &empty));
            return;
        }

        guint32 token = 0u;
        bool has_token = g_variant_lookup(options, "token", "u", &token) != FALSE;
        g_variant_unref(options);

        if (has_token) {
            DtPortalPrintPrepared *prep = take_prepared_print_token(ctx, token, app_id);
            GVariantBuilder empty;
            g_variant_builder_init(&empty, G_VARIANT_TYPE("a{sv}"));
            if (!prep) {
                unlink(staged);
                g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 2u, &empty));
                return;
            }
            char err_buf[256] = {0};
            bool ok = submit_staged_print_job(
                staged, prep->printer, prep->output_uri, prep->paper,
                prep->duplex, prep->orientation, prep->page_range,
                prep->copies, title, err_buf, sizeof(err_buf)
            );
            unlink(staged);
            prep->in_use = false;
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(ua{sv})", ok ? 0u : 2u, &empty)
            );
            return;
        }

        /* No prior PreparePrint token: open Motif Print dialog with staged PDF */
        DtPortalRequest *req = dtportal_alloc_request(
            ctx, DTPORTAL_REQ_PRINT, handle, app_id, invocation
        );
        if (!req) {
            unlink(staged);
            GVariantBuilder empty;
            g_variant_builder_init(&empty, G_VARIANT_TYPE("a{sv}"));
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 2u, &empty));
            return;
        }
        snprintf(req->print_title, sizeof(req->print_title), "%s", title ? title : "Print");
        snprintf(req->print_staged_pdf, sizeof(req->print_staged_pdf), "%s", staged);
        req->print_copies = 1;
        snprintf(req->print_paper, sizeof(req->print_paper), "Letter");
        snprintf(req->print_duplex, sizeof(req->print_duplex), "simplex");
        snprintf(req->print_orientation, sizeof(req->print_orientation), "portrait");
        open_motif_print_dialog(ctx, req, title);
        return;
    }

    g_dbus_method_invocation_return_dbus_error(
        invocation, "org.freedesktop.DBus.Error.UnknownMethod", "Unknown Print method"
    );
}

/* =========================================================================
 * 2. Notification Portal (org.freedesktop.impl.portal.Notification)
 * ========================================================================= */

static void free_notif_slot(DtPortalNotifEntry *e) {
    if (!e || !e->in_use) return;
    for (int i = 0; i < e->action_count && i <= DTPORTAL_MAX_NOTIF_BUTTONS; ++i) {
        if (e->actions[i].target) {
            g_variant_unref(e->actions[i].target);
            e->actions[i].target = NULL;
        }
    }
    memset(e, 0, sizeof(*e));
}

static DtPortalNotifEntry *find_notif_by_app_id(
    DtPortalCtx *ctx, const char *app_id, const char *portal_id
) {
    if (!ctx || !app_id || !portal_id) return NULL;
    for (int i = 0; i < DTPORTAL_MAX_NOTIFICATIONS; ++i) {
        DtPortalNotifEntry *e = &ctx->notifications[i];
        if (e->in_use &&
            strcmp(e->app_id, app_id) == 0 &&
            strcmp(e->portal_id, portal_id) == 0) {
            return e;
        }
    }
    return NULL;
}

static DtPortalNotifEntry *find_notif_by_fdo_id(DtPortalCtx *ctx, uint32_t fdo_id) {
    if (!ctx || fdo_id == 0u) return NULL;
    for (int i = 0; i < DTPORTAL_MAX_NOTIFICATIONS; ++i) {
        DtPortalNotifEntry *e = &ctx->notifications[i];
        if (e->in_use && e->fdo_id == fdo_id) return e;
    }
    return NULL;
}

static void on_fdo_action_invoked(
    GDBusConnection *conn, const gchar *sender, const gchar *obj_path,
    const gchar *iface, const gchar *sig_name, GVariant *params, gpointer user_data
) {
    (void)conn; (void)sender; (void)obj_path; (void)iface; (void)sig_name;
    DtPortalCtx *ctx = (DtPortalCtx *)user_data;
    if (!ctx || !ctx->bus) return;

    guint32 fdo_id = 0u;
    const char *action_key = NULL;
    g_variant_get(params, "(u&s)", &fdo_id, &action_key);

    DtPortalNotifEntry *e = find_notif_by_fdo_id(ctx, fdo_id);
    if (!e || !action_key) return;

    const char *portal_action = NULL;
    GVariant *target = NULL;
    for (int i = 0; i < e->action_count; ++i) {
        if (strcmp(e->actions[i].key, action_key) == 0) {
            portal_action = e->actions[i].action;
            target = e->actions[i].target;
            break;
        }
    }
    if (!portal_action || !portal_action[0]) return;

    GVariantBuilder param_arr;
    g_variant_builder_init(&param_arr, G_VARIANT_TYPE("av"));
    if (target) {
        g_variant_builder_add(&param_arr, "v", target);
    }

    g_dbus_connection_emit_signal(
        ctx->bus,
        NULL,
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.impl.portal.Notification",
        "ActionInvoked",
        g_variant_new("(sssav)", e->app_id, e->portal_id, portal_action, &param_arr),
        NULL
    );
}

static void on_fdo_notification_closed(
    GDBusConnection *conn, const gchar *sender, const gchar *obj_path,
    const gchar *iface, const gchar *sig_name, GVariant *params, gpointer user_data
) {
    (void)conn; (void)sender; (void)obj_path; (void)iface; (void)sig_name;
    DtPortalCtx *ctx = (DtPortalCtx *)user_data;
    if (!ctx) return;

    guint32 fdo_id = 0u, reason = 0u;
    g_variant_get(params, "(uu)", &fdo_id, &reason);
    (void)reason;

    DtPortalNotifEntry *e = find_notif_by_fdo_id(ctx, fdo_id);
    if (e) free_notif_slot(e);
}

void dtportal_init_notification_watch(DtPortalCtx *ctx) {
    if (!ctx || !ctx->bus) return;
    if (!ctx->notif_action_sub_id) {
        ctx->notif_action_sub_id = g_dbus_connection_signal_subscribe(
            ctx->bus,
            NULL,
            "org.freedesktop.Notifications",
            "ActionInvoked",
            "/org/freedesktop/Notifications",
            NULL,
            G_DBUS_SIGNAL_FLAGS_NONE,
            on_fdo_action_invoked,
            ctx,
            NULL
        );
    }
    if (!ctx->notif_closed_sub_id) {
        ctx->notif_closed_sub_id = g_dbus_connection_signal_subscribe(
            ctx->bus,
            NULL,
            "org.freedesktop.Notifications",
            "NotificationClosed",
            "/org/freedesktop/Notifications",
            NULL,
            G_DBUS_SIGNAL_FLAGS_NONE,
            on_fdo_notification_closed,
            ctx,
            NULL
        );
    }
}

void dtportal_cleanup_notifications(DtPortalCtx *ctx) {
    if (!ctx) return;
    if (ctx->bus) {
        if (ctx->notif_action_sub_id) {
            g_dbus_connection_signal_unsubscribe(ctx->bus, ctx->notif_action_sub_id);
            ctx->notif_action_sub_id = 0;
        }
        if (ctx->notif_closed_sub_id) {
            g_dbus_connection_signal_unsubscribe(ctx->bus, ctx->notif_closed_sub_id);
            ctx->notif_closed_sub_id = 0;
        }
    }
    for (int i = 0; i < DTPORTAL_MAX_NOTIFICATIONS; ++i) {
        if (ctx->notifications[i].in_use) {
            free_notif_slot(&ctx->notifications[i]);
        }
    }
}

typedef struct {
    DtPortalCtx *ctx;
    char app_id[128];
    char portal_id[128];
} NotifCallCookie;

static void on_fdo_notify_done(GObject *src, GAsyncResult *res, gpointer user_data) {
    NotifCallCookie *cookie = (NotifCallCookie *)user_data;
    GError *err = NULL;
    GVariant *ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, &err);
    if (ret) {
        guint32 fdo_id = 0u;
        g_variant_get(ret, "(u)", &fdo_id);
        g_variant_unref(ret);
        DtPortalNotifEntry *e = find_notif_by_app_id(
            cookie->ctx, cookie->app_id, cookie->portal_id
        );
        if (e) {
            e->fdo_id = fdo_id;
        } else if (fdo_id != 0u && cookie->ctx && cookie->ctx->bus) {
            /* Notification was removed while Notify was in flight; close it now */
            g_dbus_connection_call(
                cookie->ctx->bus,
                "org.freedesktop.Notifications",
                "/org/freedesktop/Notifications",
                "org.freedesktop.Notifications",
                "CloseNotification",
                g_variant_new("(u)", fdo_id),
                NULL,
                G_DBUS_CALL_FLAGS_NONE,
                2000,
                NULL,
                NULL,
                NULL
            );
        }
    }
    if (err) g_error_free(err);
    g_free(cookie);
}

void dtportal_handle_notification(
    DtPortalCtx *ctx,
    const char *method_name,
    GVariant *parameters,
    GDBusMethodInvocation *invocation
) {
    if (strcmp(method_name, "AddNotification") == 0) {
        const char *app_id = NULL, *portal_id = NULL;
        GVariant *notif = NULL;
        g_variant_get(parameters, "(&s&s@a{sv})", &app_id, &portal_id, &notif);

        const char *title = NULL, *body = NULL, *priority = NULL, *category = NULL;
        const char *def_action = NULL;
        g_variant_lookup(notif, "title", "&s", &title);
        g_variant_lookup(notif, "body", "&s", &body);
        g_variant_lookup(notif, "priority", "&s", &priority);
        g_variant_lookup(notif, "category", "&s", &category);
        g_variant_lookup(notif, "default-action", "&s", &def_action);

        /* Icon may be a string or a GIcon serialized tuple; extract string if simple */
        char icon_name[128] = {0};
        GVariant *icon_v = g_variant_lookup_value(notif, "icon", NULL);
        if (icon_v) {
            if (g_variant_is_of_type(icon_v, G_VARIANT_TYPE_STRING)) {
                snprintf(icon_name, sizeof(icon_name), "%s", g_variant_get_string(icon_v, NULL));
            } else if (g_variant_is_of_type(icon_v, G_VARIANT_TYPE("(sv)"))) {
                const char *itype = NULL;
                GVariant *ival = NULL;
                g_variant_get(icon_v, "(&sv)", &itype, &ival);
                if (itype && strcmp(itype, "themed") == 0 && ival &&
                    g_variant_is_of_type(ival, G_VARIANT_TYPE_STRING_ARRAY) &&
                    g_variant_n_children(ival) > 0) {
                    const char *first = NULL;
                    g_variant_get_child(ival, 0, "&s", &first);
                    if (first) snprintf(icon_name, sizeof(icon_name), "%s", first);
                }
                if (ival) g_variant_unref(ival);
            }
            g_variant_unref(icon_v);
        }

        /* Allocate or replace existing tracking slot */
        uint32_t replaces_id = 0u;
        DtPortalNotifEntry *slot = find_notif_by_app_id(ctx, app_id, portal_id);
        if (slot) {
            replaces_id = slot->fdo_id;
            free_notif_slot(slot);
        } else {
            for (int i = 0; i < DTPORTAL_MAX_NOTIFICATIONS; ++i) {
                if (!ctx->notifications[i].in_use) {
                    slot = &ctx->notifications[i];
                    break;
                }
            }
            if (!slot) {
                free_notif_slot(&ctx->notifications[0]);
                slot = &ctx->notifications[0];
            }
        }
        slot->in_use = true;
        slot->fdo_id = replaces_id;
        snprintf(slot->app_id, sizeof(slot->app_id), "%s", app_id ? app_id : "");
        snprintf(slot->portal_id, sizeof(slot->portal_id), "%s", portal_id ? portal_id : "");

        GVariantBuilder actions_b;
        g_variant_builder_init(&actions_b, G_VARIANT_TYPE("as"));

        if (def_action && def_action[0]) {
            DtPortalNotifAction *a = &slot->actions[slot->action_count++];
            snprintf(a->key, sizeof(a->key), "default");
            snprintf(a->action, sizeof(a->action), "%s", def_action);
            a->target = g_variant_lookup_value(notif, "default-action-target", NULL);
            g_variant_builder_add(&actions_b, "s", "default");
            g_variant_builder_add(&actions_b, "s", "Open");
        }

        GVariant *buttons_v = g_variant_lookup_value(notif, "buttons", G_VARIANT_TYPE("aa{sv}"));
        if (buttons_v) {
            GVariantIter bit;
            g_variant_iter_init(&bit, buttons_v);
            GVariant *btn = NULL;
            int btn_idx = 0;
            while (slot->action_count <= DTPORTAL_MAX_NOTIF_BUTTONS &&
                   (btn = g_variant_iter_next_value(&bit)) != NULL) {
                const char *blabel = NULL, *baction = NULL;
                g_variant_lookup(btn, "label", "&s", &blabel);
                g_variant_lookup(btn, "action", "&s", &baction);
                if (blabel && baction && baction[0]) {
                    DtPortalNotifAction *a = &slot->actions[slot->action_count++];
                    snprintf(a->key, sizeof(a->key), "btn%d", btn_idx++);
                    snprintf(a->action, sizeof(a->action), "%s", baction);
                    a->target = g_variant_lookup_value(btn, "target", NULL);
                    g_variant_builder_add(&actions_b, "s", a->key);
                    g_variant_builder_add(&actions_b, "s", blabel);
                }
                g_variant_unref(btn);
            }
            g_variant_unref(buttons_v);
        }

        guint8 urgency = 1u;
        if (priority) {
            if (strcmp(priority, "low") == 0) urgency = 0u;
            else if (strcmp(priority, "urgent") == 0 || strcmp(priority, "high") == 0) urgency = 2u;
        }

        GVariantBuilder hints_b;
        g_variant_builder_init(&hints_b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&hints_b, "{sv}", "urgency", g_variant_new_byte(urgency));
        if (app_id && app_id[0]) {
            g_variant_builder_add(&hints_b, "{sv}", "desktop-entry", g_variant_new_string(app_id));
        }
        if (category && category[0]) {
            g_variant_builder_add(&hints_b, "{sv}", "category", g_variant_new_string(category));
        }

        if (ctx->bus) {
            NotifCallCookie *cookie = g_new0(NotifCallCookie, 1);
            cookie->ctx = ctx;
            snprintf(cookie->app_id, sizeof(cookie->app_id), "%s", slot->app_id);
            snprintf(cookie->portal_id, sizeof(cookie->portal_id), "%s", slot->portal_id);

            g_dbus_connection_call(
                ctx->bus,
                "org.freedesktop.Notifications",
                "/org/freedesktop/Notifications",
                "org.freedesktop.Notifications",
                "Notify",
                g_variant_new(
                    "(susssasa{sv}i)",
                    (app_id && app_id[0]) ? app_id : "CDE Portal",
                    replaces_id,
                    icon_name,
                    title ? title : "",
                    body ? body : "",
                    &actions_b,
                    &hints_b,
                    (gint32)-1
                ),
                G_VARIANT_TYPE("(u)"),
                G_DBUS_CALL_FLAGS_NONE,
                3000,
                NULL,
                on_fdo_notify_done,
                cookie
            );
        } else {
            g_variant_builder_clear(&actions_b);
            g_variant_builder_clear(&hints_b);
        }

        g_variant_unref(notif);
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }

    if (strcmp(method_name, "RemoveNotification") == 0) {
        const char *app_id = NULL, *portal_id = NULL;
        g_variant_get(parameters, "(&s&s)", &app_id, &portal_id);

        DtPortalNotifEntry *slot = find_notif_by_app_id(ctx, app_id, portal_id);
        if (slot) {
            uint32_t fdo_id = slot->fdo_id;
            free_notif_slot(slot);
            if (fdo_id != 0u && ctx->bus) {
                g_dbus_connection_call(
                    ctx->bus,
                    "org.freedesktop.Notifications",
                    "/org/freedesktop/Notifications",
                    "org.freedesktop.Notifications",
                    "CloseNotification",
                    g_variant_new("(u)", fdo_id),
                    NULL,
                    G_DBUS_CALL_FLAGS_NONE,
                    2000,
                    NULL,
                    NULL,
                    NULL
                );
            }
        }
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }

    g_dbus_method_invocation_return_dbus_error(
        invocation, "org.freedesktop.DBus.Error.UnknownMethod", "Unknown Notification method"
    );
}

/* =========================================================================
 * 3. InputCapture Portal (org.freedesktop.impl.portal.InputCapture)
 * ========================================================================= */

static void get_primary_zone_dims(DtPortalCtx *ctx, uint32_t *out_w, uint32_t *out_h) {
    uint32_t w = (ctx && ctx->output_w > 0u) ? ctx->output_w : 0u;
    uint32_t h = (ctx && ctx->output_h > 0u) ? ctx->output_h : 0u;
    if ((w == 0u || h == 0u) && ctx && ctx->dpy) {
        int scr = DefaultScreen(ctx->dpy);
        int dw = DisplayWidth(ctx->dpy, scr);
        int dh = DisplayHeight(ctx->dpy, scr);
        if (dw > 0 && dh > 0) {
            w = (uint32_t)dw;
            h = (uint32_t)dh;
        }
    }
    if (w == 0u || h == 0u) {
        w = 1920u;
        h = 1080u;
    }
    *out_w = w;
    *out_h = h;
}

static bool validate_barrier_on_zone(
    int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t zw, uint32_t zh
) {
    int32_t w = (int32_t)zw;
    int32_t h = (int32_t)zh;
    /* Must be strictly horizontal or strictly vertical with positive length */
    if (x1 == x2 && y1 != y2) {
        int32_t ymin = (y1 < y2) ? y1 : y2;
        int32_t ymax = (y1 > y2) ? y1 : y2;
        if ((x1 == 0 || x1 == w) && ymin >= 0 && ymax <= h) return true;
    } else if (y1 == y2 && x1 != x2) {
        int32_t xmin = (x1 < x2) ? x1 : x2;
        int32_t xmax = (x1 > x2) ? x1 : x2;
        if ((y1 == 0 || y1 == h) && xmin >= 0 && xmax <= w) return true;
    }
    return false;
}

static void complete_ic_create(DtPortalRequest *req, uint32_t response) {
    if (!req || !req->in_use) return;
    GDBusMethodInvocation *inv = req->invocation;
    req->invocation = NULL;
    DtPortalCtx *ctx = req->ctx;

    DtPortalSession *sess = dtportal_find_session(ctx, req->session_path);
    GVariantBuilder res;
    g_variant_builder_init(&res, G_VARIANT_TYPE("a{sv}"));

    if (response == 0u && sess && sess->kind == DTPORTAL_SESS_INPUT_CAPTURE) {
        sess->started = true;
        sess->ic_zone_set = 1u;
        g_variant_builder_add(&res, "{sv}", "capabilities",
                              g_variant_new_uint32(sess->ic_capabilities));
        g_variant_builder_add(&res, "{sv}", "session_handle",
                              g_variant_new_string(sess->session_path));
    } else if (sess && sess->kind == DTPORTAL_SESS_INPUT_CAPTURE) {
        dtportal_close_session(sess, false);
    }

    if (inv) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(ua{sv})", response, &res));
    } else {
        g_variant_builder_clear(&res);
    }
    dtportal_free_request(req);
    dtportal_write_test_state(ctx);
}

static void on_ic_allow(Widget w, XtPointer cd, XtPointer cbs) {
    (void)w; (void)cbs;
    complete_ic_create((DtPortalRequest *)cd, 0u);
}

static void on_ic_deny(Widget w, XtPointer cd, XtPointer cbs) {
    (void)w; (void)cbs;
    complete_ic_create((DtPortalRequest *)cd, 1u);
}

static void emit_ic_signal(
    DtPortalCtx *ctx,
    DtPortalSession *sess,
    const char *sig_name,
    GVariantBuilder *opts_builder
) {
    if (!ctx || !ctx->bus || !sess) {
        if (opts_builder) g_variant_builder_clear(opts_builder);
        return;
    }
    g_dbus_connection_emit_signal(
        ctx->bus,
        sess->sender[0] ? sess->sender : NULL,
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.impl.portal.InputCapture",
        sig_name,
        g_variant_new("(oa{sv})", sess->session_path, opts_builder),
        NULL
    );
}

static void sync_ic_barriers_to_wm(DtPortalCtx *ctx, const DtPortalSession *sess) {
    if (!ctx || !sess || sess->kind != DTPORTAL_SESS_INPUT_CAPTURE) return;
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "f.clear_portal_barriers %s", sess->session_key);
    dtportal_send_wm_request(ctx, cmd);
    for (int i = 0; i < sess->ic_barrier_count; ++i) {
        const DtPortalBarrier *b = &sess->ic_barriers[i];
        snprintf(cmd, sizeof(cmd), "f.register_portal_barrier %s %u %d %d %d %d",
                 sess->session_key, (unsigned int)b->barrier_id,
                 (int)b->x1, (int)b->y1, (int)b->x2, (int)b->y2);
        dtportal_send_wm_request(ctx, cmd);
    }
    snprintf(cmd, sizeof(cmd), "f.enable_portal_barriers %s %d",
             sess->session_key, sess->ic_enabled ? 1 : 0);
    dtportal_send_wm_request(ctx, cmd);
}

void dtportal_on_barrier_ipc_event(DtPortalCtx *ctx, const char *payload) {
    if (!ctx || !payload) return;
    unsigned int barrier_id = 0u;
    double cx = 0.0, cy = 0.0;
    if (sscanf(payload, "%u %lf %lf", &barrier_id, &cx, &cy) < 1) return;

    for (int i = 0; i < DTPORTAL_MAX_SESSIONS; ++i) {
        DtPortalSession *s = &ctx->sessions[i];
        if (!s->in_use || s->kind != DTPORTAL_SESS_INPUT_CAPTURE ||
            !s->started || !s->ic_enabled) {
            continue;
        }
        bool matched = false;
        for (int b = 0; b < s->ic_barrier_count; ++b) {
            if (s->ic_barriers[b].barrier_id == barrier_id) {
                matched = true;
                break;
            }
        }
        if (!matched) continue;

        ctx->next_ic_activation_id++;
        if (ctx->next_ic_activation_id == 0u) ctx->next_ic_activation_id = 1u;
        s->ic_active = true;
        s->ic_activation_id = ctx->next_ic_activation_id;

        GVariantBuilder opts;
        g_variant_builder_init(&opts, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&opts, "{sv}", "activation_id",
                              g_variant_new_uint32(s->ic_activation_id));
        g_variant_builder_add(&opts, "{sv}", "barrier_id",
                              g_variant_new_uint32(barrier_id));
        g_variant_builder_add(&opts, "{sv}", "cursor_position",
                              g_variant_new("(dd)", cx, cy));
        emit_ic_signal(ctx, s, "Activated", &opts);
        return;
    }
}

void dtportal_handle_input_capture(
    DtPortalCtx *ctx,
    const char *method_name,
    GVariant *parameters,
    GDBusMethodInvocation *invocation
) {
    const char *sender = g_dbus_method_invocation_get_sender(invocation);

    if (strcmp(method_name, "CreateSession") == 0) {
        const char *handle = NULL, *session_handle = NULL, *app_id = NULL, *parent_win = NULL;
        GVariant *options = NULL;
        g_variant_get(parameters, "(&o&o&s&s@a{sv})",
                      &handle, &session_handle, &app_id, &parent_win, &options);
        (void)parent_win;

        guint32 caps = 3u;
        if (g_variant_lookup(options, "capabilities", "u", &caps)) {
            caps &= 7u;
            if (caps == 0u) caps = 3u;
        }
        g_variant_unref(options);

        DtPortalSession *sess = dtportal_alloc_session(
            ctx, DTPORTAL_SESS_INPUT_CAPTURE, session_handle, app_id, sender
        );
        if (!sess) {
            GVariantBuilder empty;
            g_variant_builder_init(&empty, G_VARIANT_TYPE("a{sv}"));
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 2u, &empty));
            return;
        }
        sess->ic_capabilities = caps;
        sess->ic_zone_set = 1u;

        DtPortalRequest *req = dtportal_alloc_request(
            ctx, DTPORTAL_REQ_INPUT_CAPTURE_CREATE, handle, app_id, invocation
        );
        if (!req) {
            dtportal_close_session(sess, false);
            GVariantBuilder empty;
            g_variant_builder_init(&empty, G_VARIANT_TYPE("a{sv}"));
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 2u, &empty));
            return;
        }
        snprintf(req->session_path, sizeof(req->session_path), "%s", session_handle);

        char msg_txt[512];
        snprintf(msg_txt, sizeof(msg_txt),
                 "Allow \"%s\" to capture keyboard and pointer input at screen edges?",
                 (app_id && app_id[0]) ? app_id : "Input Capture Client");
        XmString xmsg = XmStringCreateLocalized(msg_txt);
        XmString xtitle = XmStringCreateLocalized("CDE Input Capture Access");
        XmString xok = XmStringCreateLocalized("Allow");
        XmString xcancel = XmStringCreateLocalized("Deny");
        Arg args[8];
        Cardinal n = 0;
        XtSetArg(args[n], XmNmessageString, xmsg); n++;
        XtSetArg(args[n], XmNdialogTitle, xtitle); n++;
        XtSetArg(args[n], XmNokLabelString, xok); n++;
        XtSetArg(args[n], XmNcancelLabelString, xcancel); n++;
        req->dialog = XmCreateWarningDialog(ctx->top_shell, "cdeInputCaptureConfirm", args, n);
        XmStringFree(xmsg);
        XmStringFree(xtitle);
        XmStringFree(xok);
        XmStringFree(xcancel);
        req->shell = XtParent(req->dialog);
        Widget hbtn = XmMessageBoxGetChild(req->dialog, XmDIALOG_HELP_BUTTON);
        if (hbtn) XtUnmanageChild(hbtn);

        XtAddCallback(req->dialog, XmNokCallback, on_ic_allow, req);
        XtAddCallback(req->dialog, XmNcancelCallback, on_ic_deny, req);
        XtManageChild(req->dialog);
        XFlush(ctx->dpy);
        dtportal_write_test_state(ctx);
        return;
    }

    if (strcmp(method_name, "GetZones") == 0) {
        const char *handle = NULL, *session_handle = NULL, *app_id = NULL;
        GVariant *options = NULL;
        g_variant_get(parameters, "(&o&o&s@a{sv})", &handle, &session_handle, &app_id, &options);
        (void)handle; (void)app_id;
        g_variant_unref(options);

        DtPortalSession *sess = dtportal_find_session(ctx, session_handle);
        GVariantBuilder res;
        g_variant_builder_init(&res, G_VARIANT_TYPE("a{sv}"));
        if (!sess || sess->kind != DTPORTAL_SESS_INPUT_CAPTURE || !sess->started) {
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 2u, &res));
            return;
        }

        uint32_t zw = 0u, zh = 0u;
        get_primary_zone_dims(ctx, &zw, &zh);

        GVariantBuilder zones;
        g_variant_builder_init(&zones, G_VARIANT_TYPE("a(uuii)"));
        g_variant_builder_add(&zones, "(uuii)", zw, zh, (gint32)0, (gint32)0);

        g_variant_builder_add(&res, "{sv}", "zones", g_variant_builder_end(&zones));
        g_variant_builder_add(&res, "{sv}", "zone_set", g_variant_new_uint32(sess->ic_zone_set));
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 0u, &res));
        return;
    }

    if (strcmp(method_name, "SetPointerBarriers") == 0) {
        const char *handle = NULL, *session_handle = NULL, *app_id = NULL;
        GVariant *options = NULL, *barriers = NULL;
        guint32 zone_set = 0u;
        g_variant_get(parameters, "(&o&o&s@a{sv}@aa{sv}u)",
                      &handle, &session_handle, &app_id, &options, &barriers, &zone_set);
        (void)handle; (void)app_id;
        g_variant_unref(options);

        DtPortalSession *sess = dtportal_find_session(ctx, session_handle);
        GVariantBuilder res;
        g_variant_builder_init(&res, G_VARIANT_TYPE("a{sv}"));
        if (!sess || sess->kind != DTPORTAL_SESS_INPUT_CAPTURE || !sess->started ||
            zone_set != sess->ic_zone_set) {
            g_variant_unref(barriers);
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 2u, &res));
            return;
        }

        uint32_t zw = 0u, zh = 0u;
        get_primary_zone_dims(ctx, &zw, &zh);

        GVariantBuilder failed;
        g_variant_builder_init(&failed, G_VARIANT_TYPE("au"));

        sess->ic_barrier_count = 0;
        GVariantIter it;
        g_variant_iter_init(&it, barriers);
        GVariant *bdict = NULL;
        while ((bdict = g_variant_iter_next_value(&it)) != NULL) {
            guint32 bid = 0u;
            gint32 x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            bool has_id = g_variant_lookup(bdict, "barrier_id", "u", &bid) != FALSE;
            bool has_pos = g_variant_lookup(bdict, "position", "(iiii)", &x1, &y1, &x2, &y2) != FALSE;
            if (has_id && has_pos &&
                sess->ic_barrier_count < DTPORTAL_MAX_BARRIERS_PER_SESSION &&
                validate_barrier_on_zone(x1, y1, x2, y2, zw, zh)) {
                DtPortalBarrier *b = &sess->ic_barriers[sess->ic_barrier_count++];
                b->barrier_id = bid;
                b->x1 = x1;
                b->y1 = y1;
                b->x2 = x2;
                b->y2 = y2;
            } else if (has_id) {
                g_variant_builder_add(&failed, "u", bid);
            }
            g_variant_unref(bdict);
        }
        g_variant_unref(barriers);

        sync_ic_barriers_to_wm(ctx, sess);
        g_variant_builder_add(&res, "{sv}", "failed_barriers", g_variant_builder_end(&failed));
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(ua{sv})", 0u, &res));
        return;
    }

    if (strcmp(method_name, "Enable") == 0) {
        const char *session_handle = NULL, *app_id = NULL;
        GVariant *options = NULL;
        g_variant_get(parameters, "(&o&s@a{sv})", &session_handle, &app_id, &options);
        (void)app_id;
        g_variant_unref(options);
        DtPortalSession *sess = dtportal_find_session(ctx, session_handle);
        if (!sess || sess->kind != DTPORTAL_SESS_INPUT_CAPTURE || !sess->started) {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.freedesktop.portal.Error.Failed", "InputCapture session not started"
            );
            return;
        }
        sess->ic_enabled = true;
        sync_ic_barriers_to_wm(ctx, sess);
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }

    if (strcmp(method_name, "Disable") == 0) {
        const char *session_handle = NULL, *app_id = NULL;
        GVariant *options = NULL;
        g_variant_get(parameters, "(&o&s@a{sv})", &session_handle, &app_id, &options);
        (void)app_id;
        g_variant_unref(options);
        DtPortalSession *sess = dtportal_find_session(ctx, session_handle);
        if (!sess || sess->kind != DTPORTAL_SESS_INPUT_CAPTURE) {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.freedesktop.portal.Error.Failed", "Unknown InputCapture session"
            );
            return;
        }
        if (sess->ic_active) {
            sess->ic_active = false;
            GVariantBuilder dopts;
            g_variant_builder_init(&dopts, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&dopts, "{sv}", "activation_id",
                                  g_variant_new_uint32(sess->ic_activation_id));
            emit_ic_signal(ctx, sess, "Deactivated", &dopts);
        }
        sess->ic_enabled = false;
        sync_ic_barriers_to_wm(ctx, sess);
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }

    if (strcmp(method_name, "Release") == 0) {
        const char *session_handle = NULL, *app_id = NULL;
        GVariant *options = NULL;
        g_variant_get(parameters, "(&o&s@a{sv})", &session_handle, &app_id, &options);
        (void)app_id;

        DtPortalSession *sess = dtportal_find_session(ctx, session_handle);
        if (!sess || sess->kind != DTPORTAL_SESS_INPUT_CAPTURE || !sess->started) {
            g_variant_unref(options);
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.freedesktop.portal.Error.Failed", "InputCapture session not started"
            );
            return;
        }

        guint32 act_id = sess->ic_activation_id;
        (void)g_variant_lookup(options, "activation_id", "u", &act_id);
        g_variant_unref(options);

        if (sess->ic_active) {
            sess->ic_active = false;
            GVariantBuilder dopts;
            g_variant_builder_init(&dopts, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&dopts, "{sv}", "activation_id",
                                  g_variant_new_uint32(act_id));
            emit_ic_signal(ctx, sess, "Deactivated", &dopts);
        }
        {
            char rel_cmd[160];
            snprintf(rel_cmd, sizeof(rel_cmd), "f.release_portal_barriers %s", sess->session_key);
            dtportal_send_wm_request(ctx, rel_cmd);
        }
        g_dbus_method_invocation_return_value(invocation, NULL);
        return;
    }

    if (strcmp(method_name, "ConnectToEIS") == 0) {
        const char *session_handle = NULL, *app_id = NULL;
        GVariant *options = NULL;
        g_variant_get(parameters, "(&o&s@a{sv})", &session_handle, &app_id, &options);
        (void)app_id;
        g_variant_unref(options);

        DtPortalSession *sess = dtportal_find_session(ctx, session_handle);
        if (!sess || sess->kind != DTPORTAL_SESS_INPUT_CAPTURE || !sess->started) {
            g_dbus_method_invocation_return_dbus_error(
                invocation, "org.freedesktop.portal.Error.Failed", "InputCapture session not started"
            );
            return;
        }
        dtportal_connect_eis_session(ctx, sess, invocation);
        return;
    }

    g_dbus_method_invocation_return_dbus_error(
        invocation, "org.freedesktop.DBus.Error.UnknownMethod", "Unknown InputCapture method"
    );
}

void dtportal_test_accept_print_or_capture(DtPortalRequest *req, const char *arg) {
    if (!req || !req->in_use) return;
    if (req->kind == DTPORTAL_REQ_PREPARE_PRINT || req->kind == DTPORTAL_REQ_PRINT) {
        complete_print_request(req, 0u, arg);
    } else if (req->kind == DTPORTAL_REQ_INPUT_CAPTURE_CREATE) {
        complete_ic_create(req, 0u);
    }
}
