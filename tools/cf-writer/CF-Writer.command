#!/usr/bin/perl
use strict;
use warnings;
use utf8;

use Cwd qw(abs_path);
use Digest::SHA;
use Encode qw(decode);
use Fcntl qw(O_RDONLY O_RDWR O_CREAT O_EXCL O_NOFOLLOW SEEK_SET LOCK_EX LOCK_NB);
use File::Spec::Functions qw(catfile);
use File::Temp qw(tempfile tempdir);
use IO::Handle;
use JSON::PP qw(decode_json);
use POSIX qw(strftime);
use Text::ParseWords qw(shellwords);

binmode STDOUT, ':encoding(UTF-8)';
binmode STDERR, ':encoding(UTF-8)';
STDOUT->autoflush(1);
umask 0077;

my $diskutil = '/usr/sbin/diskutil';
my $chunk_size = 1024 * 1024;

sub display_path {
    my ($path) = @_;
    return decode('UTF-8', $path) =~ s/\p{Cc}/?/gr;
}

sub capture {
    my (@command) = @_;
    open my $pipe, '-|', @command or die "Не удалось вызвать $command[0].\n";
    binmode $pipe, ':raw';
    local $/;
    my $output = <$pipe>;
    close $pipe or die "Не удалось получить данные от $command[0].\n";
    return $output;
}

sub plist {
    my ($file, $path) = tempfile('CFWriter-plist-XXXXXXXX', DIR => '/private/tmp', UNLINK => 1);
    binmode $file, ':raw';
    print {$file} capture(@_) or die "Не удалось сохранить ответ macOS.\n";
    close $file or die "Не удалось сохранить ответ macOS.\n";
    return decode_json(capture('/usr/bin/plutil', '-convert', 'json', '-o', '-', $path));
}

sub media_registry {
    my $media = plist('/usr/sbin/ioreg', '-r', '-c', 'IOMedia', '-d', '1', '-a');
    return { map { $_->{'BSD Name'} => $_ } grep { $_->{'BSD Name'} } @$media };
}

sub describe_card {
    my ($id, $entry, $info) = @_;
    return unless $id =~ /\Adisk[0-9]+\z/ && $entry && $entry->{Whole};
    return unless ($info->{DeviceIdentifier} // '') eq $id
        && ($info->{DeviceNode} // '') eq "/dev/$id"
        && $info->{WholeDisk} && defined($info->{Internal}) && !$info->{Internal}
        && !$info->{OSInternalMedia} && ($info->{VirtualOrPhysical} // '') eq 'Physical'
        && ($info->{RemovableMedia} || $info->{Removable}) && $info->{WritableMedia};
    my $bytes = $info->{IOKitSize} // $info->{Size} // 0;
    my $sector = $info->{DeviceBlockSize} // 0;
    my $registry_id = $entry->{IORegistryEntryID} // 0;
    return unless $bytes > 0 && $bytes == ($entry->{Size} // 0) && $registry_id > 0;
    return unless $sector >= 512 && $chunk_size % $sector == 0 && $bytes % $sector == 0;
    my $name = $info->{MediaName} || 'Съёмный носитель';
    my $volume = $info->{VolumeName} || '';
    return {
        id => $id, bytes => $bytes, sector => $sector, registry_id => $registry_id,
        name => $name =~ s/\p{Cc}/?/gr, volume => $volume =~ s/\p{Cc}/?/gr,
    };
}

sub cards {
    my $external = plist($diskutil, 'list', '-plist', 'external', 'physical');
    my $registry = media_registry();
    my @cards;
    for my $id (@{$external->{WholeDisks} // []}) {
        next unless $id =~ /\Adisk[0-9]+\z/ && $registry->{$id};
        # A reader may go offline between listing and querying its disk.
        my $info = eval { plist($diskutil, 'info', '-plist', "/dev/$id") };
        next unless $info;
        my $card = describe_card($id, $registry->{$id}, $info);
        push @cards, $card if $card;
    }
    return @cards;
}

sub require_same_card {
    my ($expected) = @_;
    my $id = $expected->{id};
    my ($card) = grep { $_->{id} eq $id } cards();
    die "Выбранная карта больше не определяется как /dev/$id. Выберите носитель заново.\n"
        unless $card && $card->{registry_id} == $expected->{registry_id}
            && $card->{bytes} == $expected->{bytes} && $card->{sector} == $expected->{sector};
}

sub run_command {
    my ($error, @command) = @_;
    system(@command) == 0 or die "$error\n";
}

sub rewind_file {
    my ($file, $name) = @_;
    sysseek($file, 0, SEEK_SET) // die "Не удалось перейти к началу $name. $!\n";
}

# Keep all reads bounded by the requested byte count, including the last block.
# The same routine copies the card, writes the image and hashes the raw readback.
sub transfer {
    my ($source, $target, $bytes, $label) = @_;
    my $sha = Digest::SHA->new(256);
    my $next_update = 0;
    for (my $done = 0; $done < $bytes;) {
        my $want = $bytes - $done < $chunk_size ? $bytes - $done : $chunk_size;
        my $count = sysread($source, my $buffer, $want);
        die "\n$label. Ошибка чтения после $done из $bytes байт. $!\n" unless defined $count;
        die "\n$label. Прочитано только $done из $bytes байт.\n" unless $count;
        if ($target) {
            for (my $written = 0; $written < $count;) {
                my $n = syswrite($target, $buffer, $count - $written, $written);
                die "\n$label. Ошибка записи на смещении " . ($done + $written) . ". $!\n" unless $n;
                $written += $n;
            }
        }
        $sha->add($buffer);
        $done += $count;
        if (-t STDOUT && (time >= $next_update || $done == $bytes)) {
            printf "\r%s  %3d%%  ", $label, 100 * $done / $bytes;
            $next_update = time + 1;
        }
    }
    print "\r$label  100%\n" if -t STDOUT;
    return $sha->hexdigest;
}

sub raw_image_size {
    my ($image, $name) = @_;
    die "Выберите файл несжатого образа диска.\n" unless -f $image;
    my $bytes = -s $image;
    my $count = sysread($image, my $header, 8);
    die "Не удалось прочитать заголовок образа. $!\n" unless defined $count;
    if ($name =~ /\.(?:dmg|sparseimage|sparsebundle|zip|gz|bz2|xz|zst|7z|rar|tar)\z/i
        || $header =~ /\A(?:PK\x03\x04|PK\x05\x06|\x1f\x8b\x08|BZh[1-9]|\xfd7zXZ\x00|7z\xbc\xaf\x27\x1c|Rar!\x1a\x07|\x28\xb5\x2f\xfd)/) {
        die "Для записи нужен распакованный посекторный образ, например .img.\n";
    }
    die "В образе должно быть целое число 512-байтовых секторов.\n" if !$bytes || $bytes % 512;
    rewind_file($image, 'образа');
    return $bytes;
}

sub lock_card {
    my ($id) = @_;
    sysopen my $lock, "/private/var/run/cf-writer-$id.lock", O_RDWR | O_CREAT | O_NOFOLLOW, 0600
        or die "Не удалось получить блокировку /dev/$id. $!\n";
    flock($lock, LOCK_EX | LOCK_NB) or die "Другая копия CF Writer уже работает с /dev/$id.\n";
    return $lock;
}

sub backup_card {
    my ($raw, $bytes, $folder, $uid, $gid) = @_;
    my $temporary = catfile($folder, 'CF-before.img.partial');
    my $result = catfile($folder, 'CF-before.img');
    sysopen my $backup, $temporary, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW, 0600
        or die "Не удалось создать файл резервной копии. $!\n";
    chown($uid, $gid, $backup) == 1 or die "Не удалось передать файл копии пользователю. $!\n";
    print "Сохраняю полную копию карты.\n";
    my $sha = transfer($raw, $backup, $bytes, 'Резервная копия');
    $backup->sync or die "\nНе удалось сохранить резервную копию на диск. $!\n";
    close $backup or die "Не удалось закрыть файл резервной копии. $!\n";
    link($temporary, $result) or die "Не удалось завершить резервную копию. $!\n";
    unlink $temporary or die "Не удалось убрать временное имя резервной копии. $!\n";
    print "Копия сохранена в ", display_path($result), "\nSHA-256 копии $sha\n";
    rewind_file($raw, 'CF');
}

sub write_card {
    my ($id, $registry_id, $capacity, $sector, $source, $bytes, $expected_sha, $backup_folder) = @_;
    die "Для доступа к карте нужны права администратора через sudo.\n"
        unless $> == 0 && ($ENV{SUDO_UID} // '') =~ /\A[0-9]+\z/
            && ($ENV{SUDO_GID} // '') =~ /\A[0-9]+\z/;
    die "Некорректные параметры записи. Запустите CF Writer.\n"
        unless @_ == 8 && $id =~ /\Adisk[0-9]+\z/
            && $registry_id =~ /\A[0-9]+\z/ && $capacity =~ /\A[0-9]+\z/
            && $sector =~ /\A[0-9]+\z/ && $bytes =~ /\A[0-9]+\z/
            && $sector >= 512 && $bytes > 0 && $bytes <= $capacity && $bytes % $sector == 0
            && $expected_sha =~ /\A[0-9a-f]{64}\z/;
    sysopen my $image, $source, O_RDONLY | O_NOFOLLOW or die "Не удалось открыть подготовленный образ. $!\n";
    binmode $image, ':raw';
    die "Образ изменился после подтверждения.\n"
        unless raw_image_size($image, $source) == $bytes
            && transfer($image, undef, $bytes, 'Проверка образа') eq $expected_sha;
    rewind_file($image, 'образа');

    my $expected = { id => $id, registry_id => $registry_id, bytes => $capacity, sector => $sector };
    my $lock = lock_card($id);
    require_same_card($expected);
    run_command("Не удалось отключить тома выбранной карты. Закройте файлы на карте и повторите.",
                $diskutil, 'unmountDisk', "/dev/$id");
    require_same_card($expected);
    sysopen my $raw, "/dev/r$id", O_RDWR | O_NOFOLLOW
        or die "Терминал не получил доступ к /dev/r$id. $!\n";
    die "Устройство /dev/r$id отсутствует.\n" unless -c $raw;
    binmode $raw, ':raw';
    require_same_card($expected);
    if (length($backup_folder)) {
        backup_card($raw, $capacity, $backup_folder, $ENV{SUDO_UID}, $ENV{SUDO_GID});
        require_same_card($expected);
    }

    print "Идёт запись. Оставьте карту подключённой до извлечения.\n";
    my $written_sha = transfer($image, $raw, $bytes, 'Запись образа');
    run_command("Ошибка сброса буферов записи.", '/bin/sync');
    die "Записанные данные отличаются от подготовленного образа.\n" unless $written_sha eq $expected_sha;
    rewind_file($raw, 'CF');
    print "Считываю записанную область с карты.\n";
    my $readback = transfer($raw, undef, $bytes, 'Проверка записи');
    die "SHA-256 не совпала. Ожидалось $expected_sha, считано $readback.\n" unless $readback eq $expected_sha;
    close $raw or die "Не удалось закрыть устройство. $!\n";
    print "Запись проверена, $bytes байт.\nSHA-256 $readback\n";
    require_same_card($expected);
    run_command("Запись проверена. Извлеките карту командой «Извлечь» в macOS.",
                $diskutil, 'eject', "/dev/$id");
    print "Карта безопасно извлечена.\n";
}

sub prompt {
    print $_[0], ' ';
    my $answer = <STDIN>;
    die "\nВвод завершён.\n" unless defined $answer;
    $answer =~ s/\r?\n\z//;
    return $answer;
}

sub choose_image {
    my $path = prompt('Перетащите файл образа сюда или введите путь и нажмите Enter.');
    return $path if -f $path;
    my @words = shellwords($path);
    return $words[0] if @words == 1;
    die "Укажите путь к одному файлу образа.\n";
}

sub show_card {
    my ($card) = @_;
    printf "  %-10s  %s  %.1f МБ  (%d байт)%s\n",
        $card->{id}, $card->{name}, $card->{bytes} / 1_000_000, $card->{bytes},
        length($card->{volume}) ? "  $card->{volume}" : '';
}

sub main {
    my (@args) = @_;
    if (@args == 1 && ($args[0] eq '--help' || $args[0] eq '-h')) {
        print "CF Writer для macOS\n\nДвойной щелчок по CF-Writer.command открывает выбор образа и карты.\n",
              "В Терминале можно передать путь к образу или указать --list для просмотра носителей.\n",
              "Поддерживаются несжатые посекторные образы. Запись подтверждается в Терминале.\n";
        return;
    }
    if (@args == 1 && $args[0] eq '--list') {
        my @cards = cards();
        show_card($_) for @cards;
        print "Внешние съёмные носители для записи не найдены.\n" unless @cards;
        return;
    }
    die "Запустите CF Writer из Терминала обычным пользователем.\n" unless -t STDIN && $> != 0;
    shift @args if @args && $args[0] eq '--';
    die "Передайте один путь к образу.\n" if @args > 1;
    print "\nCF Writer для macOS\n\n";
    my $path = @args ? $args[0] : choose_image();
    my $image = abs_path($path);
    die "Файл образа не найден.\n" unless defined($image) && -f $image;
    open my $probe, '<:raw', $image or die "Не удалось открыть образ. $!\n";
    my $size = raw_image_size($probe, $image);
    close $probe;

    my @cards = cards();
    die "Внешние съёмные носители для записи не найдены. Подключите CF через картридер.\n" unless @cards;
    print "\nВнешние съёмные носители\n";
    show_card($_) for @cards;
    my $id = prompt('Введите номер диска из списка, например disk4. Пустая строка отменяет запись.');
    return unless length $id;
    my ($card) = grep { $_->{id} eq $id } @cards;
    die "Такого диска нет в списке.\n" unless $card;
    die "Образ больше выбранной карты.\n" if $size > $card->{bytes};
    die "Размер образа должен быть кратен сектору карты ($card->{sector} байт).\n" if $size % $card->{sector};
    my $backup_home = catfile((getpwuid($<))[7], 'CF-Backups');
    print "\nОбраз ", display_path($image), " ($size байт)\nКарта\n";
    show_card($card);
    print "Данные в записываемой области карты будут заменены.\n";
    my $choice = lc decode('UTF-8', prompt('Сохранить полную резервную копию в ~/CF-Backups? [Д/н]'));
    die "Допустимые ответы «да» и «нет».\n" unless $choice =~ /\A(?:|y|yes|д|да|n|no|н|нет)\z/;
    unless (prompt("Для записи введите WRITE $id.") eq "WRITE $id") {
        print "Запись отменена.\n";
        return;
    }

    my $folder = '';
    if ($choice !~ /\A(?:n|no|н|нет)\z/) {
        mkdir($backup_home, 0700) unless -d $backup_home;
        die "Не удалось открыть каталог ~/CF-Backups.\n" unless -d $backup_home;
        my $stamp = strftime('%Y%m%d-%H%M%S', localtime);
        $folder = tempdir("CF-$stamp-$id-XXXXXXXX", DIR => $backup_home, CLEANUP => 0);
    }
    print "\nПодготавливаю копию исходного образа.\n";
    my $scratch = tempdir('CFWriter-XXXXXXXX', DIR => '/private/tmp', CLEANUP => 1);
    my $prepared = catfile($scratch, 'image.img');
    run_command("Не удалось подготовить копию образа. Проверьте свободное место на Mac.",
                '/bin/cp', '-c', $image, $prepared);
    open my $copy, '<:raw', $prepared or die "Не удалось открыть копию образа. $!\n";
    die "Размер образа изменился.\n" unless raw_image_size($copy, $image) == $size;
    my $sha = transfer($copy, undef, $size, 'SHA-256 образа');
    close $copy;
    require_same_card($card);
    my $self = abs_path($0) // die "Не удалось найти CF Writer.\n";
    print "Введите пароль администратора, если его запросит Терминал.\n";
    run_command("Операция завершилась с ошибкой. Состояние указано выше.",
        '/usr/bin/sudo', '--', '/usr/bin/perl', $self, '--write-card',
        $id, $card->{registry_id}, $card->{bytes}, $card->{sector}, $prepared, $size, $sha, $folder);
}

sub launch {
    my $worker = @ARGV && $ARGV[0] eq '--write-card';
    my $pause = !@ARGV && -t STDIN;
    local $SIG{INT} = sub { die "\nОперация прервана.\n" };
    my $ok = eval {
        if ($worker) {
            shift @ARGV;
            write_card(@ARGV);
        } else {
            main(@ARGV);
        }
        1;
    };
    print STDERR $@ unless $ok;
    if ($pause) {
        print "\nНажмите Enter, чтобы закрыть скрипт.";
        scalar <STDIN>;
    }
    return $ok ? 0 : 1;
}

exit launch() unless caller;
1;
