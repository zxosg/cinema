# Cinema workflow

After a successful SIS build, attempt to upload the verified installer to the
connected Psion's `C:/` root using PLP. The standard `python3 app/build.py`
workflow does this automatically. Use `python3 benchmark/upload-sis.py PATH`
to retry an existing package. Preserve existing installers with different
contents and report the verified destination or the upload failure.
